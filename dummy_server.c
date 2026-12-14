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
#include "ui_colors.h"
#include "shared_data.h"
#include "replayer.h"
#include "client_handler.h"
#include "dummy_server.h"
#include <fcntl.h>
#include <errno.h>
#include <netinet/tcp.h>

void perror_exit(char *message){
    perror(message);
    exit(EXIT_FAILURE);
}

struct data4thread {
    int *fd;
    int N;
};


int main(int argc, char* argv[]){
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 64*1024);

    int opt, N, port;
    while((opt = getopt(argc, argv, "n:p:")) != -1){
        switch(opt){
            case 'n':
                N = atoi(optarg);
                break;
            case 'p':
                port = atoi(optarg);
                break;
            default:
                printf(BOLD_RED "Correct use: %s [-n number of connections]\n" COLOR_RESET, argv[0]);
                return -1;
        }
    }

    // --- Socket Setup ---
    int sock;
    struct sockaddr_in server;
    struct sockaddr_in client;
    struct sockaddr *serverptr = (struct sockaddr *)&server;
    struct sockaddr *clientptr = (struct sockaddr *)&client;
    socklen_t clientlen = sizeof(client);

    if ((sock = socket(AF_INET, SOCK_STREAM, 0)) < 0) {
        perror_exit("socket");
    }

    opt = 1;
    if (setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        perror_exit("setsockopt SO_REUSEADDR");
    }

    server.sin_family = AF_INET;
    server.sin_addr.s_addr = htonl(INADDR_ANY);
    server.sin_port = htons(port);
    
    if (bind(sock, serverptr, sizeof(server)) < 0) {
        perror_exit("bind");
    }
    
    if (listen(sock, 4096) < 0) {
        perror_exit("listen");
    }

    // --- Clients Allocation ---
    int newsock1;
    int newsock2;
    struct data4thread data1, data2;
    data1.N = N/2;
    data2.N = N - data1.N;
    data1.fd = malloc(data1.N * sizeof(int));
    data2.fd = malloc(data2.N * sizeof(int));

    for(int i=0; i<N; i++){
        if (i < N/2){
            if ((newsock1 = accept(sock, clientptr, &clientlen)) < 0) {
                perror_exit("accept");
            }
            int flags = fcntl(newsock1, F_GETFL, 0);        //Setting the Non block flag for each socket
            fcntl(newsock1, F_SETFL, flags | O_NONBLOCK);
            int one = 1;
            setsockopt(newsock1, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
            
            data1.fd[i] = newsock1;
        }
        else{
            if ((newsock2 = accept(sock, clientptr, &clientlen)) < 0) {
                perror_exit("accept");
            }
            int flags = fcntl(newsock2, F_GETFL, 0);        //Setting the Non block flag for each socket
            fcntl(newsock2, F_SETFL, flags | O_NONBLOCK);
            int one = 1;
            setsockopt(newsock2, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));

            data2.fd[i-N/2] = newsock2;
        }
    }

    pthread_t thread1, thread2;
    pthread_create(&thread1, &attr, send2load, &data1);
    pthread_create(&thread2, &attr, send2load, &data2);

    pthread_join(thread1, NULL);
    pthread_join(thread2, NULL);

    close(sock);
    pthread_attr_destroy(&attr);
    free(data1.fd);
    free(data2.fd);
    return 0;
}


void *send2load(void *arg){
    struct data4thread data = *(struct data4thread *)arg;
    DummyClient *Clients;
    Clients = malloc(data.N * sizeof(DummyClient));
    for (int i=0; i<data.N; i++){
        Clients[i].fd = data.fd[i];
        Clients[i].buffer_len = 0;
        Clients[i].sent = 0;
        Clients[i].sequence = 1;
    }

    struct timespec start, current;
    clock_gettime(CLOCK_MONOTONIC, &start);
    clock_gettime(CLOCK_MONOTONIC, &current);
    long long start_time = (long long)start.tv_sec * 1000000000LL + start.tv_nsec;
    long long current_time = (long long)current.tv_sec * 1000000000LL + current.tv_nsec;
    while(current_time - start_time < 15000000000LL){
        for (int i=0; i<data.N; i++){
            if (Clients[i].sent == Clients[i].buffer_len){      //if we have sent as many bytes as we have written then the buffer is empty we need new messages
                Clients[i].sent = 0;
                Clients[i].buffer_len = 0;

                struct timespec ts;
                clock_gettime(CLOCK_MONOTONIC, &ts);
                long long now_ns = (long long)ts.tv_sec * 1000000000LL + ts.tv_nsec;

                while(Clients[i].buffer_len < 4096 - 80){       //We stop 80 bytes early to be sure that the message fits
                    Clients[i].buffer_len += snprintf(Clients[i].buffer + Clients[i].buffer_len, 4096 - Clients[i].buffer_len, "%d\t%lld\tTEST\tTEST\tTEST\tTEST\n", Clients[i].sequence, now_ns);
                    Clients[i].sequence++;
                }
            }
            while (Clients[i].sent < Clients[i].buffer_len){
                int w_bytes = write(Clients[i].fd, Clients[i].buffer + Clients[i].sent, Clients[i].buffer_len - Clients[i].sent);
                if (w_bytes > 0){
                    Clients[i].sent += w_bytes;
                }
                else{
                    if (errno == EAGAIN || errno == EWOULDBLOCK){
                        break;
                    }
                    else{
                        perror("write");
                        break;
                    }
                }
            }
        }
        clock_gettime(CLOCK_MONOTONIC, &current);
        current_time = (long long)current.tv_sec * 1000000000LL + current.tv_nsec;
    }
    
    //Closing sockets and free memory
    for (int i=0; i<data.N; i++){
        close(Clients[i].fd);
    }
    free(Clients);
    return NULL;
}
