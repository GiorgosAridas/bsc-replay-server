#include <stdio.h>
#include <sys/wait.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#include <netdb.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include "ui_colors.h"
#include "loadgen.h"
#include <sys/epoll.h>
#include <fcntl.h>
#include <errno.h>
#include <math.h>
#include <sys/resource.h>


void perror_exit(char *message){
    perror(message);
    exit(EXIT_FAILURE);
}

int main(int argc, char* argv[]){
    struct rlimit lim;
    getrlimit(RLIMIT_NOFILE, &lim);
    if (lim.rlim_cur < (rlim_t)17000){
        printf("ERROR NOT CORRECT LIMITS\n");
        return -1;
    }

    int port, N, opt, sock; 
    char *host;
    Info4thread *info[4];
    /*Command Line Arguments*/
    while ((opt = getopt(argc, argv, "p:h:n:")) != -1){
        switch(opt){
            case 'p':
                port = atoi(optarg);
                break;
            case 'h':
                host = optarg;
                break;
            case 'n':
                N = atoi(optarg);
                break;
            default:
                printf(BOLD_RED "Correct use: %s [-h hostname] [-p port] [-n number of connections]\n" COLOR_RESET, argv[0]);
                return -1;
        }
    }
   
    struct sockaddr_in server;
    struct sockaddr *serverptr = (struct sockaddr*)&server;
    struct hostent *rem;

    if ((rem = gethostbyname(host)) == NULL){
        perror_exit("gethostbyname\n");
    }

    server.sin_family = AF_INET;
    memcpy(&server.sin_addr, rem->h_addr, rem->h_length);
    server.sin_port = htons(port);
    pthread_t tids[4];

    for (int t=0; t<4; t++){
        info[t] = calloc(1, sizeof(Info4thread));    //Use of calloc so the histogram table to set to 0 
        info[t]->N = (N/4) + (t < (N % 4) ? 1 : 0);
        info[t]->server = server;
        info[t]->thread_id = t;
        pthread_create(&tids[t], NULL, open_connections, info[t]);
    }

    for (int t=0; t<4; t++){
        pthread_join(tids[t], NULL);
    }

    long long total_histograms[1016];
    long long total_msgs = 0;  
    for (int i=0; i<1016; i++){
        total_histograms[i] = info[0]->histogram[i] + info[1]->histogram[i] + info[2]->histogram[i] + info[3]->histogram[i]; 
        total_msgs += total_histograms[i];
    }
    int total_falses = info[0]->falses + info[1]->falses + info[2]->falses + info[3]->falses;
    int target = 0.99 * total_msgs;
    int amount = 0, i = 0;
    while (amount < target){
        amount += total_histograms[i];
        if (amount >= target) break;
        if (i < 1015){
            i++;
        }
        else{
            break;
        }
    }
    printf("Events: %lld | Sequence Errors: %d | Events>10s: %lld | 99percent of the messages arrived in %.3f ms\n", total_msgs, total_falses, total_histograms[1015], (1000.0 * pow(1.016, i + 1)) / 1e6);
}

void *open_connections(void *arg){
    Info4thread *info = (Info4thread *)arg;
    Connection *conns = calloc(info->N, sizeof(Connection));

    int epfd = epoll_create1(0);
    int sock;
    for (int i=0; i<info->N; i++){
        if ((sock = socket(AF_INET, SOCK_STREAM, 0)) < 0)
            perror_exit("Socket\n");
        
        if (connect(sock, (struct sockaddr*)&(info->server), sizeof(info->server)) < 0)
            perror_exit("connect\n");
        
        int flags = fcntl(sock, F_GETFL, 0);                 //Get the current flags of the socket
        fcntl(sock, F_SETFL, flags | O_NONBLOCK);            //Add the nonblock 

        conns[i].fd = sock;
        struct epoll_event ev = {0};
        ev.data.ptr = &conns[i];
        ev.events = EPOLLIN;
        epoll_ctl(epfd, EPOLL_CTL_ADD, sock, &ev);
        
        usleep(500);    //Dont make all the connections at once

    }

    int bytes_read;
    int active_conns = info->N;
    long long first_due = -1;
    struct epoll_event event_table[256];
    int falses = 0;
    while (active_conns > 0){
        char* saveptr;
        int nready = epoll_wait(epfd, event_table, 256, -1);
        for (int e=0; e<nready; e++){
            Connection *c = (Connection *)event_table[e].data.ptr;
            do{
                if ((bytes_read = read(c->fd, c->buffer + c->buffer_len, sizeof(c->buffer) - c->buffer_len - 1)) < 0){
                    if (errno == EAGAIN || errno == EWOULDBLOCK){
                        break;
                    }
                    perror_exit("problem in read from socket (viewer)\n");
                }
                else if (bytes_read == 0){
                    active_conns--;         //if there is nothing to read that means that the connection is over
                    close(c->fd);
                    break;
                }
                struct timespec real_due_time;
                clock_gettime(CLOCK_MONOTONIC, &real_due_time);
                c->buffer_len += bytes_read;
                c->buffer[c->buffer_len] = '\0';
                char *find_break = strchr(c->buffer, '\n');
                char* due_time;
                while (find_break != NULL){
                    int position = find_break - c->buffer + 1;
                    *find_break = '\0';
                    char *seq_num = strtok_r(c->buffer, "\t", &saveptr);
                    due_time = strtok_r(NULL, "\t", &saveptr);
                    if (seq_num != NULL && due_time != NULL){
                        int real_seq_num = atoi(seq_num);
                        if (real_seq_num != c->prev_seq + 1) falses++;
                        c->prev_seq = real_seq_num;
                        long long real_due = atoll(due_time);
                        if (first_due == -1){
                            first_due = real_due;
                        }

                        if (real_due - first_due >= 5000000000LL){ 
                            long long real_ns = (long long)real_due_time.tv_sec * 1000000000LL + real_due_time.tv_nsec;
                            long long latency = real_ns - real_due; 
                            find_bucket(latency, info);
                        }
                    }
                    int remaining = c->buffer_len - position;
                    memmove(c->buffer, find_break + 1, remaining);
                    c->buffer_len = remaining;
                    c->buffer[c->buffer_len] = '\0';
                    find_break = strchr(c->buffer, '\n');
                }
            }while(1);
        }
    }
    close(epfd);
    free(conns);
    info->falses = falses;
    return NULL;
}


void find_bucket(long long latency, Info4thread *info){
    if (latency <= 1000){
        info->histogram[0]++;
        return;
    }
    else if (latency > 10000000000LL){
        info->histogram[1015]++;
        return;
    }

    int index = (int)(log((double)latency / 1000.0) / log(1.016));
    if (index >= 1015) index = 1015;
    info->histogram[index]++;
    return;
}