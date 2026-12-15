#ifndef COMMON_H
#define COMMON_H
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#define OUTPUT_LIMIT 65536
#define COMMAND_LIMIT 1900
#define LINE_LIMIT (OUTPUT_LIMIT*2+256)
#ifndef TEAM_NUMBER
#define TEAM_NUMBER 0
#endif
struct reader {
    int fd;
    char buf[8192];
    size_t pos, end;
};
static inline int send_all(int fd, const void *buf, size_t n) {
    const char *p=buf;
    while(n) {
        ssize_t k=send(fd,p,n,MSG_NOSIGNAL);
        if(k<0 && errno==EINTR) continue;
        if(k<=0) return -1;
        p+=k;
        n-=(size_t)k;
    }
    return 0;
}
/* 1: complete line, 0: clean EOF, -1: error or incomplete line. */
static inline int read_line(struct reader *r,char *s,size_t cap) {
    size_t n=0;
    for(;; ) {
        if(r->pos==r->end) {
            ssize_t k=recv(r->fd,r->buf,sizeof r->buf,0);
            if(k<0 && errno==EINTR) continue;
            if(k<=0) return k==0 && n==0?0:-1;
            r->pos=0;
            r->end=(size_t)k;
        }
        char c=r->buf[r->pos++];
        if(c=='\n') {
            s[n]=0;
            return 1;
        }
        if(c==0||n+1>=cap)return -1;
        s[n++]=c;
    }
}
static inline int read_bytes(struct reader *r,void *dst,size_t n) {
    char *p=dst;
    while(n) {
        if(r->pos==r->end) {
            ssize_t k=recv(r->fd,r->buf,sizeof r->buf,0);
            if(k<0&&errno==EINTR)continue;
            if(k<=0)return -1;
            r->pos=0;
            r->end=(size_t)k;
        }
        size_t k=r->end-r->pos;
        if(k>n)k=n;
        memcpy(p,r->buf+r->pos,k);
        r->pos+=k;
        p+=k;
        n-=k;
    }
    return 0;
}
static inline int connect_tcp(const char *host,const char *port) {
    struct addrinfo hints= {
        0
    },*a,*p;
    hints.ai_family=AF_UNSPEC;
    hints.ai_socktype=SOCK_STREAM;
    if(getaddrinfo(host,port,&hints,&a))return -1;
    int fd=-1;
    for(p=a; p; p=p->ai_next) {
        fd=socket(p->ai_family,p->ai_socktype|SOCK_CLOEXEC,p->ai_protocol);
        if(fd>=0&&connect(fd,p->ai_addr,p->ai_addrlen)==0)break;
        if(fd>=0)close(fd);
        fd=-1;
    }
    freeaddrinfo(a);
    return fd;
}
static inline int number(const char *s,int lo,int hi,int *v) {
    char *e;
    errno=0;
    long x=strtol(s,&e,10);
    if(errno||!*s||*e||x<lo||x>hi)return -1;
    *v=(int)x;
    return 0;
}
static inline double now_seconds(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return t.tv_sec+t.tv_nsec/1e9;
}
static inline void hex_encode(const void *data,size_t n,char *out) {
    const unsigned char *p=data;
    const char *h="0123456789abcdef";
    if(!n) {
        strcpy(out,"-");
        return;
    }
    for(size_t i=0; i<n; i++) {
        out[2*i]=h[p[i]>>4];
        out[2*i+1]=h[p[i]&15];
    }
    out[2*n]=0;
}
static inline int hex_digit(char c) {
    if(c>='0'&&c<='9')return c-'0';
    if(c>='a'&&c<='f')return c-'a'+10;
    return -1;
}
static inline int hex_decode(const char *s,void *out,size_t cap) {
    if(!strcmp(s,"-"))return 0;
    size_t n=strlen(s);
    if(n%2||n/2>cap)return -1;
    unsigned char *p=out;
    for(size_t i=0; i<n/2; i++) {
        int a=hex_digit(s[2*i]),b=hex_digit(s[2*i+1]);
        if(a<0||b<0)return -1;
        p[i]=(a<<4)|b;
    }
    return (int)(n/2);
}
static inline void send_timeout(int fd) {
    struct timeval tv= {
        .tv_sec=0,.tv_usec=250000
    };
    setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&tv,sizeof tv);
}
#endif
