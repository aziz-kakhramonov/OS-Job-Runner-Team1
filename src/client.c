#include "common.h"
int main(int argc,char **argv) {
    if(argc<5) {
        fprintf(stderr,"usage: client host port submit|status|cancel|fetch ...\n");
        return 1;
    }
    char req[4096], line[4096];
    if(!strcmp(argv[3],"submit")) {
        int t,p=0;
        if((argc!=6&&argc!=7)||number(argv[5],1,2147483647,&t)|| (argc==7&&number(argv[6],0,9,&p))||strlen(argv[4])>COMMAND_LIMIT) {
            fprintf(stderr,"invalid submit arguments\n");
            return 1;
        }
        char hex[COMMAND_LIMIT*2+2];
        hex_encode(argv[4],strlen(argv[4]),hex);
        snprintf(req,sizeof req,"SUBMIT %d %d %s\n",t,p,hex);
    } else if(argc==5&&(!strcmp(argv[3],"status")||!strcmp(argv[3],"cancel")||!strcmp(argv[3],"fetch"))&&strlen(argv[4])<100&&!strpbrk(argv[4]," \r\n\t")) {
        snprintf(req,sizeof req,"%s %s\n",!strcmp(argv[3],"status")?"STATUS":!strcmp(argv[3],"cancel")?"CANCEL":"FETCH",argv[4]);
    } else {
        fprintf(stderr,"invalid arguments\n");
        return 1;
    }
    int fd=connect_tcp(argv[1],argv[2]);
    if(fd<0) {
        fprintf(stderr,"client: cannot connect to %s:%s\n",argv[1],argv[2]);
        return 3;
    }
    struct reader r= {
        .fd=fd
    };
    int rc=1;
    if(send_all(fd,req,strlen(req))||read_line(&r,line,sizeof line)!=1) {
        fprintf(stderr,"client: connection lost\n");
        goto end;
    }
    if(!strncmp(line,"DATA ",5)) {
        int n;
        if(number(line+5,0,OUTPUT_LIMIT,&n))goto end;
        char b[OUTPUT_LIMIT];
        if(read_bytes(&r,b,n)==0&&fwrite(b,1,n,stdout)==(size_t)n)rc=0;
    } else if(!strncmp(line,"OK ",3)) {
        puts(line+3);
        rc=0;
    } else if(!strncmp(line,"UNKNOWN ",8)) {
        puts(line+8);
        rc=2;
    } else if(!strncmp(line,"ERR ",4)) {
        puts(line+4);
        rc=1;
    } else if(!strncmp(line,"NOTFIN ",7)) {
        fprintf(stderr,"%s\n",line+7);
        rc=1;
    } else fprintf(stderr,"client: %s\n",line);
    end: close(fd);
    return rc;
}
