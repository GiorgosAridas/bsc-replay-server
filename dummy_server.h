#ifndef DUMMY_SERVER_H
#define DUMMY_SERVER_H

void *send2load(void *arg);

typedef struct {
    int fd;     //Save the socket
    int sequence;   //Which is the correct sequence for each client
    char buffer[4096];  //Personal buffer for each user
    int buffer_len;
    int sent;   //How many bytes have been sent
} DummyClient;


#endif