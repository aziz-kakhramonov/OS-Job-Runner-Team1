#include "common.h"
#include "journal.h"
#include <pthread.h>
#include <sys/stat.h>
#include <limits.h>
enum state {
    QUEUED,RUNNING,DONE,KILLED_TIMEOUT,KILLED_SIGNAL,CANCELLED
};
struct worker;
struct job {
    long id;
    int timeout,priority,code,cancelling;
    enum state state;
    double queued_at;
    char hex[COMMAND_LIMIT*2+2];
    struct worker *worker;
    struct job *next;
};
struct worker {
    int fd,k,busy;
    struct worker *next;
};
static struct job *jobs,*tail;
static struct worker *workers;
static long next_id=1;
static int journal_fd=-1;
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed=PTHREAD_COND_INITIALIZER;
static volatile sig_atomic_t stopping;
static void on_term(int sig) {
    (void)sig;
    stopping=1;
}
static void id_text(long id,char *b,size_t n) {
    snprintf(b,n,"T%d-%ld",TEAM_NUMBER,id);
}
static struct job *find(long id) {
    for(struct job *j=jobs; j; j=j->next)if(j->id==id)return j;
    return NULL;
}
static struct job *find_text(const char *id) {
    char b[64];
    for(struct job *j=jobs; j; j=j->next) {
        id_text(j->id,b,sizeof b);
        if(!strcmp(id,b))return j;
    }
    return NULL;
}
static const char *state_name(enum state s) {
    switch(s) {
        case QUEUED:return "QUEUED";
        case RUNNING:return "RUNNING";
        case DONE:return "DONE";
        case KILLED_TIMEOUT:return "KILLED TIMEOUT";
        case KILLED_SIGNAL:return "KILLED SIGNAL";
        case CANCELLED:return "CANCELLED";
    }
    return "INVALID";
}
static void status_text(struct job *j,char *b,size_t n) {
    char id[64];
    id_text(j->id,id,sizeof id);
    if(j->state==DONE||j->state==KILLED_SIGNAL)snprintf(b,n,"%s %s %d",id,state_name(j->state),j->code);
    else snprintf(b,n,"%s %s",id,state_name(j->state));
}
static void add_job(struct job *j) {
    if(tail)tail->next=j;
    else jobs=j;
    tail=j;
    if(j->id>=next_id)next_id=j->id+1;
    j->queued_at=now_seconds();
}
static void apply_state(struct job *j,enum state s,int code) {
    j->state=s;
    j->code=code;
    if(s==QUEUED)j->queued_at=now_seconds();
}
/* The caller holds lock. Journal before applying a visible change. */
static int set_state(struct job *j,enum state s,int code) {
    char line[128],id[64];
    id_text(j->id,id,sizeof id);
    snprintf(line,sizeof line,"STATE %s %d %d",id,s,code);
    if(journal_append(journal_fd,line))return -1;
    apply_state(j,s,code);
    pthread_cond_broadcast(&changed);
    return 0;
}
static void replay(const char *line) {
    long id;
    int team,t,p,s,c;
    char hex[COMMAND_LIMIT*2+2];
    if(sscanf(line,"SUBMIT T%d-%ld %d %d %3800s",&team,&id,&t,&p,hex)==5&&team==TEAM_NUMBER&&id>0&&id<LONG_MAX&&!find(id)&&t>0&&p>=0&&p<=9) {
        struct job *j=calloc(1,sizeof *j);
        if(!j) {
            perror("calloc");
            exit(1);
        }
        j->id=id;
        j->timeout=t;
        j->priority=p;
        strcpy(j->hex,hex);
        add_job(j);
    } else if(sscanf(line,"STATE T%d-%ld %d %d",&team,&id,&s,&c)==4&&team==TEAM_NUMBER&&s>=QUEUED&&s<=CANCELLED) {
        struct job *j=find(id);
        if(j)apply_state(j,s,c);
    }
}
static void output_path(struct job *j,char *b,size_t n) {
    char id[64];
    id_text(j->id,id,sizeof id);
    snprintf(b,n,"out/%s",id);
}
static int save_output(struct job *j,const void *data,size_t n) {
    char path[128],tmp[144];
    output_path(j,path,sizeof path);
    snprintf(tmp,sizeof tmp,"%s.tmp",path);
    int fd=open(tmp,O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC,0600);
    if(fd<0)return -1;
    const char *p=data;
    int err=0;
    while(n) {
        ssize_t k=write(fd,p,n);
        if(k<0&&errno==EINTR)continue;
        if(k<=0) {
            err=1;
            break;
        }
        p+=k;
        n-=k;
    }
    if(fsync(fd))err=1;
    if(close(fd))err=1;
    if(!err&&rename(tmp,path)==0) {
        int d=open("out",O_RDONLY|O_DIRECTORY|O_CLOEXEC);
        if(d<0)return -1;
        err=fsync(d);
        close(d);
        return err;
    }
    unlink(tmp);
    return -1;
}
/* Priority increases by one every five seconds, capped at 9; FIFO on ties. */
static int effective(struct job *j,double now) {
    double age=(now-j->queued_at)/5;
    return age>=9-j->priority?9:j->priority+(int)age;
}
static struct job *choose_job(void) {
    struct job *best=NULL;
    double now=now_seconds();
    for(struct job *j=jobs; j; j=j->next)if(j->state==QUEUED&&(!best||effective(j,now)>effective(best,now)))best=j;
    return best;
}
static void dispatch(void) {
    for(struct worker *w=workers; w; w=w->next) {
        while(w->busy<w->k) {
            struct job *j=choose_job();
            if(!j)return;
            if(set_state(j,RUNNING,0))return;
            j->worker=w;
            w->busy++;
            char msg[4096],id[64];
            id_text(j->id,id,sizeof id);
            snprintf(msg,sizeof msg,"RUN %s %d %s\n",id,j->timeout,j->hex);
            if(send_all(w->fd,msg,strlen(msg))) {
                shutdown(w->fd,SHUT_RDWR);
                break;
            }
            printf("server: dispatch %s priority=%d effective=%d\n",id,j->priority,effective(j,now_seconds()));
        }
    }
}
static void reply(int fd,const char *tag,const char *text) {
    char b[512];
    snprintf(b,sizeof b,"%s %s\n",tag,text);
    send_all(fd,b,strlen(b));
}
static void handle_client(int fd,char *line) {
    char *save=NULL,*verb=strtok_r(line," ",&save),*arg=strtok_r(NULL," ",&save);
    if(!verb||!arg) {
        reply(fd,"ERROR","bad request");
        return;
    }
    pthread_mutex_lock(&lock);
    if(!strcmp(verb,"SUBMIT")) {
        char *p=strtok_r(NULL," ",&save),*hex=strtok_r(NULL," ",&save);
        int t,pr;
        unsigned char raw[COMMAND_LIMIT];
        if(!p||!hex||strtok_r(NULL," ",&save)||number(arg,1,INT_MAX,&t)||number(p,0,9,&pr)||hex_decode(hex,raw,sizeof raw)<0||next_id==LONG_MAX) {
            reply(fd,"ERROR","invalid submit");
            goto end;
        }
        struct job *j=calloc(1,sizeof *j);
        if(!j) {
            reply(fd,"ERROR","allocation failed");
            goto end;
        }
        j->id=next_id;
        j->timeout=t;
        j->priority=pr;
        strcpy(j->hex,hex);
        char entry[JOURNAL_LINE],id[64];
        id_text(j->id,id,sizeof id);
        snprintf(entry,sizeof entry,"SUBMIT %s %d %d %s",id,t,pr,hex);
        if(journal_append(journal_fd,entry)) {
            free(j);
            reply(fd,"ERROR","journal failed");
            goto end;
        }
        add_job(j);
        printf("server: accepted %s\n",id);
        reply(fd,"OK",id);
        dispatch();
        goto end;
    }
    struct job *j=find_text(arg);
    char b[160];
    if(!j) {
        snprintf(b,sizeof b,"%.100s UNKNOWN",arg);
        reply(fd,"UNKNOWN",b);
        goto end;
    }
    if(!strcmp(verb,"STATUS")) {
        status_text(j,b,sizeof b);
        reply(fd,"OK",b);
    } else if(!strcmp(verb,"FETCH")) {
        if(j->state==QUEUED||j->state==RUNNING) {
            snprintf(b,sizeof b,"%s NOT FINISHED",arg);
            reply(fd,"NOTFIN",b);
        } else {
            char path[128],data[OUTPUT_LIMIT];
            output_path(j,path,sizeof path);
            int f=open(path,O_RDONLY|O_CLOEXEC);
            size_t n=0;
            if(f<0) {
                reply(fd,"ERROR","output unavailable");
                goto end;
            }
            while(n<sizeof data) {
                ssize_t k=read(f,data+n,sizeof data-n);
                if(k<0&&errno==EINTR)continue;
                if(k<=0)break;
                n+=k;
            }
            close(f);
            pthread_mutex_unlock(&lock);
            snprintf(b,sizeof b,"DATA %zu\n",n);
            if(!send_all(fd,b,strlen(b)))send_all(fd,data,n);
            return;
        }
    } else if(!strcmp(verb,"CANCEL")) {
        if(j->state==QUEUED) {
            if(save_output(j,"",0)||set_state(j,CANCELLED,0)) {
                reply(fd,"ERROR","cancel persistence failed");
                goto end;
            }
        } else if(j->state==RUNNING) {
            if(!j->cancelling) {
                j->cancelling=1;
                snprintf(b,sizeof b,"STOP %s\n",arg);
                if(!j->worker||send_all(j->worker->fd,b,strlen(b))) {
                    if(j->worker)shutdown(j->worker->fd,SHUT_RDWR);
                }
            }
            struct timespec deadline;
            clock_gettime(CLOCK_REALTIME,&deadline);
            deadline.tv_sec+=5;
            while(j->state==RUNNING) {
                if(pthread_cond_timedwait(&changed,&lock,&deadline)==ETIMEDOUT)break;
            }
            if(j->state==RUNNING) {
                reply(fd,"ERROR","cancel not confirmed");
                goto end;
            }
        } else {
            snprintf(b,sizeof b,"%s ALREADY FINISHED",arg);
            reply(fd,"ERR",b);
            goto end;
        }
        if(j->state==CANCELLED) {
            status_text(j,b,sizeof b);
            reply(fd,"OK",b);
        } else {
            snprintf(b,sizeof b,"%s ALREADY FINISHED",arg);
            reply(fd,"ERR",b);
        }
    } else reply(fd,"ERROR","bad verb");
    end:pthread_mutex_unlock(&lock);
}
static void worker_session(int fd,struct reader *r,int k) {
    struct worker w= {
        .fd=fd,.k=k
    };
    char *line=malloc(LINE_LIMIT);
    if(!line)return;
    pthread_mutex_lock(&lock);
    w.next=workers;
    workers=&w;
    printf("server: worker connected K=%d\n",k);
    dispatch();
    pthread_mutex_unlock(&lock);
    while(read_line(r,line,LINE_LIMIT)==1) {
        char *save=NULL,*verb=strtok_r(line," ",&save),*id=strtok_r(NULL," ",&save),*kind=strtok_r(NULL," ",&save),*code=strtok_r(NULL," ",&save),*hex=strtok_r(NULL," ",&save);
        int s,c;
        if(!verb||strcmp(verb,"RESULT")||!id||!kind||!code||!hex||number(kind,DONE,CANCELLED,&s)||number(code,0,255,&c))break;
        unsigned char data[OUTPUT_LIMIT];
        int n=hex_decode(hex,data,sizeof data);
        if(n<0)break;
        pthread_mutex_lock(&lock);
        struct job *j=find_text(id);
        if(j&&j->state==RUNNING&&j->worker==&w) {
            if(save_output(j,data,n)||set_state(j,s,c)) {
                pthread_mutex_unlock(&lock);
                break;
            }
            j->worker=NULL;
            j->cancelling=0;
            w.busy--;
            char b[128];
            status_text(j,b,sizeof b);
            printf("server: finished %s\n",b);
            dispatch();
        }
        pthread_mutex_unlock(&lock);
    }
    pthread_mutex_lock(&lock);
    struct worker **pp=&workers;
    while(*pp&&*pp!=&w)pp=&(*pp)->next;
    if(*pp)*pp=w.next;
    for(struct job *j=jobs; j; j=j->next)if(j->worker==&w) {
        if(j->cancelling) {
            if(save_output(j,"",0)||set_state(j,CANCELLED,0))stopping=1;
        } else if(set_state(j,QUEUED,0))stopping=1;
        j->worker=NULL;
        j->cancelling=0;
    }
    dispatch();
    pthread_mutex_unlock(&lock);
    free(line);
}
static void *connection(void *arg) {
    int fd=*(int*)arg;
    free(arg);
    struct reader r= {
        .fd=fd
    };
    char line[4096];
    send_timeout(fd);
    if(read_line(&r,line,sizeof line)==1) {
        int k;
        if(!strncmp(line,"WORKER ",7)&&!number(line+7,1,1024,&k))worker_session(fd,&r,k);
        else handle_client(fd,line);
    }
    close(fd);
    return NULL;
}
int main(int argc,char **argv) {
    int port;
    if(argc!=2||number(argv[1],1,65535,&port)) {
        fprintf(stderr,"usage: server port\n");
        return 1;
    }
    setvbuf(stdout,NULL,_IOLBF,0);
    struct sigaction sa= {
        .sa_handler=on_term
    };
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM,&sa,NULL);
    sigaction(SIGINT,&sa,NULL);
    signal(SIGPIPE,SIG_IGN);
    if(mkdir("out",0700)&&errno!=EEXIST) {
        perror("out");
        return 1;
    }
    int r=journal_read_open("jobs.log");
    char line[JOURNAL_LINE];
    while(journal_next(r,line,sizeof line)==1)replay(line);
    journal_read_close(r);
    journal_fd=journal_open("jobs.log");
    if(journal_fd<0) {
        perror("journal");
        return 1;
    }
    for(struct job *j=jobs; j; j=j->next)if(j->state==RUNNING&&set_state(j,QUEUED,0))return 1;
    int fd=socket(AF_INET,SOCK_STREAM|SOCK_CLOEXEC,0),yes=1;
    struct sockaddr_in a= {
        .sin_family=AF_INET,.sin_port=htons(port),.sin_addr.s_addr=INADDR_ANY
    };
    if(fd<0||setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof yes)||bind(fd,(struct sockaddr*)&a,sizeof a)||listen(fd,128)) {
        perror("listen");
        return 1;
    }
    printf("server: listening on port %d\n",port);
    while(!stopping) {
        struct pollfd p= {
            fd,POLLIN,0
        };
        if(poll(&p,1,100)<=0)continue;
        if(!(p.revents&POLLIN))continue;
        int c=accept4(fd,NULL,NULL,SOCK_CLOEXEC);
        if(c<0)continue;
        printf("server: client connected\n");
        int *v=malloc(sizeof *v);
        pthread_t th;
        if(!v) {
            close(c);
            continue;
        }
        *v=c;
        if(pthread_create(&th,NULL,connection,v)) {
            free(v);
            close(c);
        } else pthread_detach(th);
    }
    puts("server: shutting down");
    close(fd);
    return 0;
}
