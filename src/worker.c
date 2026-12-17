#include "common.h"
#include <sys/wait.h>
#include <limits.h>
enum result {
    DONE=2,KILLED_TIMEOUT,KILLED_SIGNAL,CANCELLED
};
struct job {
    pid_t pid;
    int fd,reaped,status,reason;
    char id[64];
    double deadline;
    size_t len;
    unsigned char data[OUTPUT_LIMIT];
};
static volatile sig_atomic_t stopping;
static void on_term(int sig) {
    (void)sig;
    stopping=1;
}
static void terminate_job(struct job *j,int reason) {
    if(!j->reason)j->reason=reason;
    kill(-j->pid,SIGKILL);
}
static void drain(struct job *j) {
    if(j->fd<0)return;
    unsigned char b[8192];
    for(int i=0; i<32; i++) {
        ssize_t n=read(j->fd,b,sizeof b);
        if(n>0) {
            size_t k=(size_t)n;
            if(k>OUTPUT_LIMIT-j->len)k=OUTPUT_LIMIT-j->len;
            memcpy(j->data+j->len,b,k);
            j->len+=k;
        } else if(n==0) {
            close(j->fd);
            j->fd=-1;
            break;
        } else if(errno==EINTR)continue;
        else if(errno==EAGAIN||errno==EWOULDBLOCK)break;
        else {
            close(j->fd);
            j->fd=-1;
            break;
        }
    }
}
static int report(int fd,const char *id,int kind,int code,const void *data,size_t n) {
    char *b=malloc(LINE_LIMIT);
    if(!b)return -1;
    int head=snprintf(b,LINE_LIMIT,"RESULT %s %d %d ",id,kind,code);
    hex_encode(data,n,b+head);
    size_t len=strlen(b);
    b[len++]='\n';
    int rc=send_all(fd,b,len);
    free(b);
    return rc;
}
static int run_job(struct job *j,const char *id,int timeout,const char *hex) {
    char cmd[COMMAND_LIMIT+1];
    int n=hex_decode(hex,cmd,COMMAND_LIMIT);
    if(n<0||memchr(cmd,0,n))return -1;
    cmd[n]=0;
    int p[2];
    if(pipe2(p,O_CLOEXEC))return -1;
    pid_t pid=fork();
    if(pid<0) {
        close(p[0]);
        close(p[1]);
        return -1;
    }
    if(pid==0) {
        setpgid(0,0);
        struct sigaction sa= {
            .sa_handler=SIG_DFL
        };
        sigemptyset(&sa.sa_mask);
        sigaction(SIGTERM,&sa,NULL);
        sigaction(SIGINT,&sa,NULL);
        sigaction(SIGPIPE,&sa,NULL);
        close(p[0]);
        if(dup2(p[1],STDOUT_FILENO)<0||dup2(p[1],STDERR_FILENO)<0)_exit(127);
        close(p[1]);
        int null=open("/dev/null",O_RDONLY);
        if(null>=0) {
            dup2(null,STDIN_FILENO);
            if(null!=STDIN_FILENO)close(null);
        }
        execl("/bin/sh","sh","-c",cmd,(char*)NULL);
        _exit(127);
    }
    close(p[1]);
    setpgid(pid,pid);
    int flags=fcntl(p[0],F_GETFL);
    fcntl(p[0],F_SETFL,flags|O_NONBLOCK);
    memset(j,0,sizeof *j);
    j->pid=pid;
    j->fd=p[0];
    j->deadline=now_seconds()+timeout;
    snprintf(j->id,sizeof j->id,"%s",id);
    return 0;
}
/* Keep a partial TCP line across poll iterations. A peer that stalls halfway
* through a command must not prevent timers, reaping or SIGTERM cleanup. */
static int receive_command(struct reader *r,char *line,size_t cap,size_t *used) {
    for(;; ) {
        if(r->pos==r->end) {
            ssize_t n=recv(r->fd,r->buf,sizeof r->buf,MSG_DONTWAIT);
            if(n<0&&(errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR))return 2;
            if(n<=0)return -1;
            r->pos=0;
            r->end=(size_t)n;
        }
        char c=r->buf[r->pos++];
        if(c=='\n') {
            line[*used]=0;
            *used=0;
            return 1;
        }
        if(c==0||*used+1>=cap)return -1;
        line[(*used)++]=c;
    }
}
static int finish(int fd,struct job *j,int connected) {
    int kind,code=0;
    if(j->reason) {
        kind=j->reason;
        if(kind==KILLED_SIGNAL)code=9;
    } else if(WIFEXITED(j->status)) {
        kind=DONE;
        code=WEXITSTATUS(j->status);
    } else {
        kind=KILLED_SIGNAL;
        code=WIFSIGNALED(j->status)?WTERMSIG(j->status):9;
    }
    int rc=connected?report(fd,j->id,kind,code,j->data,j->len):0;
    if(j->fd>=0)close(j->fd);
    j->pid=0;
    return rc;
}
int main(int argc,char **argv) {
    int k=1;
    if((argc!=3&&argc!=4)||(argc==4&&number(argv[3],1,1024,&k))) {
        fprintf(stderr,"usage: worker host port [K]\n");
        return 1;
    }
    struct sigaction sa= {
        .sa_handler=on_term
    };
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM,&sa,NULL);
    sigaction(SIGINT,&sa,NULL);
    signal(SIGPIPE,SIG_IGN);
    setvbuf(stdout,NULL,_IOLBF,0);
    int fd=connect_tcp(argv[1],argv[2]);
    if(fd<0) {
        perror("worker connect");
        return 1;
    }
    send_timeout(fd);
    char line[4096];
    snprintf(line,sizeof line,"WORKER %d\n",k);
    if(send_all(fd,line,strlen(line))) {
        close(fd);
        return 1;
    }
    printf("worker: connected to %s:%s, K=%d\n",argv[1],argv[2],k);
    struct job *jobs=calloc(k,sizeof *jobs);
    struct pollfd *pf=calloc(k+1,sizeof *pf);
    if(!jobs||!pf) {
        close(fd);
        return 1;
    }
    struct reader r= {
        .fd=fd
    };
    int connected=1;
    size_t used=0;
    while(!stopping) {
        pf[0]=(struct pollfd) {
            fd,POLLIN,0
        };
        for(int i=0; i<k; i++)pf[i+1]=(struct pollfd) {
            jobs[i].pid?jobs[i].fd:-1,POLLIN,0
        };
        int ready=poll(pf,k+1,r.pos<r.end?0:30);
        if(ready<0&&errno!=EINTR)break;
        if(stopping)break;
        if((pf[0].revents&(POLLIN|POLLHUP|POLLERR))||r.pos<r.end) {
            int received=receive_command(&r,line,sizeof line,&used);
            if(received<0) {
                connected=0;
                break;
            }
            if(received==1) {
                char *save=NULL,*verb=strtok_r(line," ",&save),*id=strtok_r(NULL," ",&save);
                if(verb&&id&&strlen(id)<64) {
                    if(!strcmp(verb,"RUN")) {
                        char *t=strtok_r(NULL," ",&save),*hex=strtok_r(NULL," ",&save);
                        int timeout,i;
                        for(i=0; i<k&&jobs[i].pid; i++);
                        if(!t||!hex||number(t,1,INT_MAX,&timeout)||i==k||run_job(&jobs[i],id,timeout,hex)) {
                            if(report(fd,id,DONE,127,"",0)) {
                                connected=0;
                                break;
                            }
                        }
                    } else if(!strcmp(verb,"STOP")) {
                        for(int i=0; i<k; i++)if(jobs[i].pid&&!strcmp(jobs[i].id,id))terminate_job(&jobs[i],CANCELLED);
                    }
                }
            }
        }
        for(int i=0; i<k; i++) {
            struct job *j=&jobs[i];
            if(!j->pid)continue;
            drain(j);
            if(!j->reaped) {
                pid_t p=waitpid(j->pid,&j->status,WNOHANG);
                if(p==j->pid) {
                    j->reaped=1;
                    kill(-j->pid,SIGKILL); /* leftover members of the job's group */
                    drain(j);              /* output already written stays */
                    if(j->fd>=0) {
                        close(j->fd);      /* do not wait for EOF held by escapees */
                        j->fd=-1;
                    }
                }
            }
            if(!j->reaped&&now_seconds()>=j->deadline)terminate_job(j,KILLED_TIMEOUT);
            if(j->reaped&&j->fd<0) {
                if(finish(fd,j,connected)) {
                    connected=0;
                    stopping=1;
                    break;
                }
            }
        }
    }
    /* Kill every group first, then reap. Reports are best effort and bounded. */
    for(int i=0; i<k; i++)if(jobs[i].pid) {
        jobs[i].reason=KILLED_SIGNAL;
        terminate_job(&jobs[i],KILLED_SIGNAL);
    }
    double end=now_seconds()+1.2;
    for(int i=0; i<k; i++) {
        struct job *j=&jobs[i];
        if(!j->pid)continue;
        if(!j->reaped) {
            while(waitpid(j->pid,&j->status,0)<0&&errno==EINTR) {
            }
            j->reaped=1;
        }
        drain(j);
        if(finish(fd,j,connected&&now_seconds()<end))connected=0;
    }
    close(fd);
    free(pf);
    free(jobs);
    puts("worker: shutting down");
    return 0;
}
