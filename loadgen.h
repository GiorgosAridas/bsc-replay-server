#ifndef LOAD_GEN_H
#define LOAD_GEN_H

void find_bucket(long long latency, Info4thread *info);
void *open_connections(void *arg);

typedef struct {
    int N;   //Number of connections to open
    struct sockaddr_in server;
    int thread_id;
    uint64_t histogram[1016];
    int falses;  //how many wrong sequences
} Info4thread;


typedef struct{
    int fd; //Save the socket
    char buffer[2048];   //Where the message of its socket is stored
    int buffer_len;
    int prev_seq;
} Connection;

#endif