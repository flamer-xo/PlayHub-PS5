// GPL-3.0-or-later. Strict HTTPS client restricted to GitHub release hosts.
// Uses Mbed TLS 3.6.4 + embedded Mozilla CA roots directly (avoiding libSceSsl's
// 0x8095f00c UNKNOWN_CA failure under elevated payload credentials).
#if !defined(PROSPERO) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "update_http.hpp"

#include "mbedtls/build_info.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/entropy.h"
#include "mbedtls/error.h"
#include "mbedtls/platform.h"
#include "mbedtls/platform_time.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"
#include "psa/crypto.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#if defined(PROSPERO)
extern int sceNetInit(void);
extern int sceNetPoolCreate(const char* name,int size,int flags);
extern int sceNetPoolDestroy(int poolId);
extern int sceNetResolverCreate(const char* name,int poolId,int flags);
extern int sceNetResolverDestroy(int resolverId);
extern int sceNetResolverStartNtoa(int resolverId,const char* hostname,struct in_addr* addr,
                                   int timeout_us,int retries,int flags);
extern int sceNetGetRandom(uint32_t* out);
#define TROFY_SO_NBIO 0x1200
#else
#include <sys/random.h>
#endif

extern const unsigned char trofy_updater_ca_pem[];
extern const unsigned long trofy_updater_ca_pem_size;

#define TROFY_BIO_ERR_RECV (-0x004C)
#define TROFY_BIO_ERR_SEND (-0x004E)
#define TROFY_MAX_URL_LEN  2048
#define TROFY_MAX_HDR_BYTES 32768
#define TROFY_CONNECT_TIMEOUT_MS 5000
#define TROFY_CHECK_RECV_TIMEOUT_MS 6000
#define TROFY_DL_RECV_TIMEOUT_MS 20000

static int eq_nocase(const char* a,size_t len,const char* b) {
    size_t blen=strlen(b);
    if(len!=blen)return 0;
    for(size_t i=0;i<len;i++){
        if(tolower((unsigned char)a[i])!=tolower((unsigned char)b[i]))return 0;
    }
    return 1;
}

static int parse_url(const char* url,const char** out_host,size_t* out_hlen,
                     int* out_https,int* out_port,const char** out_path) {
    if(!url||!url[0])return 0;
    for(const char* p=url;*p;p++){
        unsigned char c=(unsigned char)*p;
        if(c<=0x20||c>=0x7f)return 0;
    }
    int is_https=0;
    const char* rest=NULL;
    if(strncmp(url,"https://",8)==0){is_https=1;rest=url+8;}
    else if(strncmp(url,"http://",7)==0){is_https=0;rest=url+7;}
    else return 0;

    const char* auth_end=rest;
    while(*auth_end&&*auth_end!='/'&&*auth_end!='?'&&*auth_end!='#')auth_end++;
    if(auth_end==rest)return 0;
    // Reject userinfo (@) spoofing or IPv6 brackets.
    for(const char* p=rest;p<auth_end;p++){
        if(*p=='@'||*p=='['||*p==']')return 0;
    }
    const char* colon=NULL;
    for(const char* p=rest;p<auth_end;p++){
        if(*p==':'){if(colon)return 0;colon=p;}
    }
    size_t hlen=colon?(size_t)(colon-rest):(size_t)(auth_end-rest);
    if(hlen==0||hlen>253)return 0;
    int port=is_https?443:80;
    if(colon){
        const char* ps=colon+1;
        if(ps>=auth_end)return 0;
        long v=0;
        for(const char* p=ps;p<auth_end;p++){
            if(*p<'0'||*p>'9')return 0;
            v=v*10+(*p-'0');
            if(v>65535)return 0;
        }
        if(v<=0)return 0;
        port=(int)v;
    }
    *out_host=rest;
    *out_hlen=hlen;
    if(out_https)*out_https=is_https;
    if(out_port)*out_port=port;
    if(out_path)*out_path=(*auth_end=='/')?auth_end:"/";
    return 1;
}

int trofy_is_allowed_update_url(const char* url,int allow_loopback_http) {
    const char* host=NULL;
    size_t hlen=0;
    int is_https=0,port=0;
    if(!parse_url(url,&host,&hlen,&is_https,&port,NULL))return 0;
#ifdef TROFY_UPDATER_TEST
    if(allow_loopback_http&&(eq_nocase(host,hlen,"127.0.0.1")||eq_nocase(host,hlen,"localhost")))return 1;
#else
    (void)allow_loopback_http;
#endif
    if(!is_https||port!=443)return 0;
    static const char* const allowed[]={
        "github.com",
        "api.github.com",
        "objects.githubusercontent.com",
        "release-assets.githubusercontent.com",
        "raw.githubusercontent.com",
    };
    for(size_t i=0;i<sizeof(allowed)/sizeof(allowed[0]);i++){
        if(eq_nocase(host,hlen,allowed[i]))return 1;
    }
    return 0;
}

static void fail_res(trofy_http_result_t* res,long status,const char* code) {
    if(!res)return;
    res->ok=0;
    res->http_status=status;
    snprintf(res->error,sizeof(res->error),"%s",code?code:"NET:ERROR");
}

static long long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return (long long)ts.tv_sec*1000LL+ts.tv_nsec/1000000LL;
}

/* ---- Mbed TLS platform hooks (no filesystem access) ----------------------- */

static mbedtls_time_t trofy_wall_time(mbedtls_time_t* t) {
    struct timespec ts;
    mbedtls_time_t now=0;
    if(clock_gettime(CLOCK_REALTIME,&ts)==0)now=(mbedtls_time_t)ts.tv_sec;
    if(t)*t=now;
    return now;
}

struct tm* mbedtls_platform_gmtime_r(const mbedtls_time_t* tt,struct tm* tm_buf) {
    return gmtime_r(tt,tm_buf);
}

int mbedtls_hardware_poll(void* data,unsigned char* output,size_t len,size_t* olen) {
    (void)data;
    *olen=0;
    if(!len)return 0;
#if defined(PROSPERO)
    size_t done=0;
    while(done<len){
        uint32_t word=0;
        if(sceNetGetRandom(&word)!=0)return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
        size_t chunk=len-done;
        if(chunk>sizeof(word))chunk=sizeof(word);
        memcpy(output+done,&word,chunk);
        done+=chunk;
    }
    *olen=len;
    return 0;
#else
    size_t done=0;
    while(done<len){
        ssize_t n=getrandom(output+done,len-done,0);
        if(n<0&&errno==EINTR)continue;
        if(n<=0)return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
        done+=(size_t)n;
    }
    *olen=len;
    return 0;
#endif
}

typedef struct {
    int ready;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context drbg;
    mbedtls_x509_crt ca;
} trofy_tls_globals_t;

static trofy_tls_globals_t g_tls;

#ifdef TROFY_UPDATER_TEST
static unsigned char* g_test_ca_buf=NULL;
#endif

static int tls_globals_init(trofy_http_result_t* res) {
    if(g_tls.ready)return 0;
#if defined(PROSPERO)
    int nrc=sceNetInit();
    if(nrc<0&&nrc!=(int)0x80410101u){
        char msg[64];
        snprintf(msg,sizeof(msg),"NET:INIT:%08x",(unsigned)nrc);
        fail_res(res,0,msg);
        return -1;
    }
#endif
    mbedtls_platform_set_time(trofy_wall_time);
    if(psa_crypto_init()!=PSA_SUCCESS){
        fail_res(res,0,"NET:PSA_INIT");
        return -1;
    }
    mbedtls_entropy_init(&g_tls.entropy);
    mbedtls_ctr_drbg_init(&g_tls.drbg);
    mbedtls_x509_crt_init(&g_tls.ca);

    static const unsigned char pers[]="trofy_updater_tls";
    int rc=mbedtls_ctr_drbg_seed(&g_tls.drbg,mbedtls_entropy_func,&g_tls.entropy,pers,sizeof(pers)-1);
    if(rc!=0){
        fail_res(res,0,"NET:RNG_INIT");
        return -1;
    }

    const unsigned char* pem=trofy_updater_ca_pem;
    size_t pem_len=(size_t)trofy_updater_ca_pem_size;
#ifdef TROFY_UPDATER_TEST
    const char* ca_file=getenv("TROFY_TEST_CA_FILE");
    if(ca_file&&ca_file[0]){
        FILE* f=fopen(ca_file,"rb");
        if(!f){fail_res(res,0,"NET:CA_FILE");return -1;}
        if(fseek(f,0,SEEK_END)!=0){fclose(f);fail_res(res,0,"NET:CA_FILE");return -1;}
        long sz=ftell(f);
        if(sz<=0||sz>4*1024*1024){fclose(f);fail_res(res,0,"NET:CA_FILE");return -1;}
        rewind(f);
        free(g_test_ca_buf);
        g_test_ca_buf=(unsigned char*)malloc((size_t)sz+1);
        if(!g_test_ca_buf||fread(g_test_ca_buf,1,(size_t)sz,f)!=(size_t)sz){
            fclose(f);fail_res(res,0,"NET:CA_FILE");return -1;
        }
        fclose(f);
        g_test_ca_buf[sz]='\0';
        pem=g_test_ca_buf;
        pem_len=(size_t)sz+1;
    }
#endif
    rc=mbedtls_x509_crt_parse(&g_tls.ca,pem,pem_len);
    if(rc<0||g_tls.ca.raw.len==0){
        fail_res(res,0,"NET:CA_INIT");
        return -1;
    }
    g_tls.ready=1;
    return 0;
}

/* ---- Non-blocking DNS + TCP + Mbed TLS BIO -------------------------------- */

static int set_nonblocking(int fd) {
#if defined(PROSPERO)
    int on=1;
    return setsockopt(fd,SOL_SOCKET,TROFY_SO_NBIO,&on,sizeof(on));
#else
    int flags=fcntl(fd,F_GETFL,0);
    if(flags<0)return -1;
    return fcntl(fd,F_SETFL,flags|O_NONBLOCK);
#endif
}

static int resolve_ipv4(const char* host,struct in_addr* out_addr,trofy_http_result_t* res) {
    if(inet_pton(AF_INET,host,out_addr)==1)return 0;
#if defined(PROSPERO)
    int rc=sceNetInit();
    if(rc<0&&rc!=(int)0x80410101u){fail_res(res,0,"NET:INIT");return -1;}
    int pool=sceNetPoolCreate("trofy_dns",32*1024,0);
    if(pool<0){fail_res(res,0,"NET:POOL");return -1;}
    int rid=sceNetResolverCreate("trofy_dns_r",pool,0);
    if(rid<0){sceNetPoolDestroy(pool);fail_res(res,0,"NET:DNS");return -1;}
    rc=sceNetResolverStartNtoa(rid,host,out_addr,4000000,1,0);
    sceNetResolverDestroy(rid);
    sceNetPoolDestroy(pool);
    if(rc<0){fail_res(res,0,"NET:DNS");return -1;}
    return 0;
#else
    struct addrinfo hints;
    memset(&hints,0,sizeof(hints));
    hints.ai_family=AF_INET;
    hints.ai_socktype=SOCK_STREAM;
    struct addrinfo* list=NULL;
    if(getaddrinfo(host,NULL,&hints,&list)!=0||!list){
        fail_res(res,0,"NET:DNS");
        return -1;
    }
    *out_addr=((struct sockaddr_in*)list->ai_addr)->sin_addr;
    freeaddrinfo(list);
    return 0;
#endif
}

static int tcp_connect_host(const char* host,int port,trofy_http_cancel_fn cancel,void* cancel_ctx,
                            int* out_fd,trofy_http_result_t* res) {
    struct in_addr ip4;
    if(resolve_ipv4(host,&ip4,res)!=0)return -1;
    int fd=socket(AF_INET,SOCK_STREAM,0);
    if(fd<0){fail_res(res,0,"NET:SOCKET");return -1;}
    if(set_nonblocking(fd)!=0){close(fd);fail_res(res,0,"NET:SOCKET");return -1;}
    int nodelay=1;
    (void)setsockopt(fd,IPPROTO_TCP,TCP_NODELAY,&nodelay,sizeof(nodelay));

    struct sockaddr_in sa;
    memset(&sa,0,sizeof(sa));
#if defined(PROSPERO)
    sa.sin_len=(uint8_t)sizeof(sa);
#endif
    sa.sin_family=AF_INET;
    sa.sin_port=htons((uint16_t)port);
    sa.sin_addr=ip4;

    if(connect(fd,(struct sockaddr*)&sa,sizeof(sa))!=0){
        if(errno!=EINPROGRESS){
            close(fd);
            fail_res(res,0,"NET:CONNECT");
            return -1;
        }
        long long deadline=now_ms()+TROFY_CONNECT_TIMEOUT_MS;
        for(;;){
            if(cancel&&cancel(cancel_ctx)){close(fd);fail_res(res,0,"UPDATE:CANCELED");return -1;}
            long long left=deadline-now_ms();
            if(left<=0){close(fd);fail_res(res,0,"NET:TIMEOUT");return -1;}
            int slice=(left>150)?150:(int)left;
            struct pollfd pfd={fd,POLLOUT,0};
            int pr=poll(&pfd,1,slice);
            if(pr<0){
                if(errno==EINTR)continue;
                close(fd);fail_res(res,0,"NET:CONNECT");return -1;
            }
            if(pr==0)continue;
            int so_err=0;
            socklen_t slen=sizeof(so_err);
            if(getsockopt(fd,SOL_SOCKET,SO_ERROR,&so_err,&slen)!=0||so_err!=0){
                close(fd);fail_res(res,0,"NET:CONNECT");return -1;
            }
            break;
        }
    }
    *out_fd=fd;
    return 0;
}

typedef struct {
    int fd;
    int is_tls;
    int canceled;
    unsigned int default_timeout_ms;
    trofy_http_cancel_fn cancel;
    void* cancel_ctx;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    int tls_ready;
} http_conn_t;

static int bio_send_cb(void* opaque,const unsigned char* buf,size_t len) {
    http_conn_t* c=(http_conn_t*)opaque;
    if(!c||c->fd<0)return TROFY_BIO_ERR_SEND;
    if(c->cancel&&c->cancel(c->cancel_ctx)){c->canceled=1;return TROFY_BIO_ERR_SEND;}
    ssize_t n=send(c->fd,buf,len,0);
    if(n>=0)return (int)n;
    if(errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR)return MBEDTLS_ERR_SSL_WANT_WRITE;
    return TROFY_BIO_ERR_SEND;
}

static int bio_recv_timeout_cb(void* opaque,unsigned char* buf,size_t len,uint32_t timeout_ms) {
    http_conn_t* c=(http_conn_t*)opaque;
    if(!c||c->fd<0)return TROFY_BIO_ERR_RECV;
    uint32_t limit=timeout_ms?timeout_ms:c->default_timeout_ms;
    long long deadline=now_ms()+(long long)limit;
    for(;;){
        if(c->cancel&&c->cancel(c->cancel_ctx)){c->canceled=1;return TROFY_BIO_ERR_RECV;}
        ssize_t n=recv(c->fd,buf,len,0);
        if(n>=0)return (int)n;
        if(errno!=EAGAIN&&errno!=EWOULDBLOCK&&errno!=EINTR)return TROFY_BIO_ERR_RECV;
        long long left=deadline-now_ms();
        if(left<=0)return MBEDTLS_ERR_SSL_TIMEOUT;
        int slice=(left>150)?150:(int)left;
        struct pollfd pfd={c->fd,POLLIN,0};
        int pr=poll(&pfd,1,slice);
        if(pr<0&&errno!=EINTR)return TROFY_BIO_ERR_RECV;
    }
}

static int bio_recv_cb(void* opaque,unsigned char* buf,size_t len) {
    return bio_recv_timeout_cb(opaque,buf,len,((http_conn_t*)opaque)->default_timeout_ms);
}

static void conn_close(http_conn_t* c) {
    if(!c)return;
    if(c->tls_ready){
        mbedtls_ssl_free(&c->ssl);
        mbedtls_ssl_config_free(&c->conf);
        c->tls_ready=0;
    }
    if(c->fd>=0){close(c->fd);c->fd=-1;}
}

static int conn_poll_wait(http_conn_t* c,short events,int timeout_ms) {
    long long deadline=now_ms()+timeout_ms;
    for(;;){
        if(c->cancel&&c->cancel(c->cancel_ctx)){c->canceled=1;return -1;}
        long long left=deadline-now_ms();
        if(left<=0)return 0;
        int slice=(left>150)?150:(int)left;
        struct pollfd pfd={c->fd,events,0};
        int pr=poll(&pfd,1,slice);
        if(pr<0){if(errno==EINTR)continue;return -1;}
        if(pr>0)return 1;
    }
}

static void map_tls_failure(http_conn_t* c,int rc,trofy_http_result_t* res) {
    if(c->canceled){fail_res(res,0,"UPDATE:CANCELED");return;}
    if(rc==MBEDTLS_ERR_SSL_TIMEOUT){fail_res(res,0,"NET:TIMEOUT");return;}
    uint32_t vflags=mbedtls_ssl_get_verify_result(&c->ssl);
    if(vflags!=0&&vflags!=(uint32_t)-1){
        if(vflags&(MBEDTLS_X509_BADCERT_EXPIRED|MBEDTLS_X509_BADCERT_FUTURE)){
            fail_res(res,0,"NET:TLS_DATE");return;
        }
        if(vflags&MBEDTLS_X509_BADCERT_CN_MISMATCH){
            fail_res(res,0,"NET:TLS_HOST");return;
        }
        if(vflags&MBEDTLS_X509_BADCERT_NOT_TRUSTED){
            fail_res(res,0,"NET:TLS_CA");return;
        }
        fail_res(res,0,"NET:TLS_VERIFY");
        return;
    }
    char msg[64];
    snprintf(msg,sizeof(msg),"NET:TLS:%08x",(unsigned)(-rc));
    fail_res(res,0,msg);
}

static int conn_open(http_conn_t* c,const char* host,int port,int is_tls,unsigned int recv_timeout_ms,
                     trofy_http_cancel_fn cancel,void* cancel_ctx,trofy_http_result_t* res) {
    memset(c,0,sizeof(*c));
    c->fd=-1;
    c->is_tls=is_tls;
    c->default_timeout_ms=recv_timeout_ms;
    c->cancel=cancel;
    c->cancel_ctx=cancel_ctx;

    if(is_tls&&tls_globals_init(res)!=0)return -1;
    if(tcp_connect_host(host,port,cancel,cancel_ctx,&c->fd,res)!=0)return -1;
    if(!is_tls)return 0;

    mbedtls_ssl_init(&c->ssl);
    mbedtls_ssl_config_init(&c->conf);
    c->tls_ready=1;

    if(mbedtls_ssl_config_defaults(&c->conf,MBEDTLS_SSL_IS_CLIENT,MBEDTLS_SSL_TRANSPORT_STREAM,MBEDTLS_SSL_PRESET_DEFAULT)!=0){
        fail_res(res,0,"NET:TLS_CFG");return -1;
    }
    mbedtls_ssl_conf_authmode(&c->conf,MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&c->conf,&g_tls.ca,NULL);
    mbedtls_ssl_conf_rng(&c->conf,mbedtls_ctr_drbg_random,&g_tls.drbg);
    mbedtls_ssl_conf_read_timeout(&c->conf,recv_timeout_ms);
    if(mbedtls_ssl_setup(&c->ssl,&c->conf)!=0||mbedtls_ssl_set_hostname(&c->ssl,host)!=0){
        fail_res(res,0,"NET:TLS_CFG");return -1;
    }
    mbedtls_ssl_set_bio(&c->ssl,c,bio_send_cb,bio_recv_cb,bio_recv_timeout_cb);

    for(;;){
        if(cancel&&cancel(cancel_ctx)){fail_res(res,0,"UPDATE:CANCELED");return -1;}
        int rc=mbedtls_ssl_handshake(&c->ssl);
        if(rc==0)break;
        if(rc==MBEDTLS_ERR_SSL_WANT_WRITE){
            int w=conn_poll_wait(c,POLLOUT,(int)recv_timeout_ms);
            if(w>0)continue;
            fail_res(res,0,c->canceled?"UPDATE:CANCELED":(w==0?"NET:TIMEOUT":"NET:TLS_IO"));
            return -1;
        }
        if(rc==MBEDTLS_ERR_SSL_WANT_READ||rc==MBEDTLS_ERR_SSL_ASYNC_IN_PROGRESS
           ||rc==MBEDTLS_ERR_SSL_CRYPTO_IN_PROGRESS||rc==MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET){
            continue;
        }
        map_tls_failure(c,rc,res);
        return -1;
    }
    return 0;
}

static int conn_write_all(http_conn_t* c,const unsigned char* data,size_t len,trofy_http_result_t* res) {
    size_t sent=0;
    while(sent<len){
        if(c->cancel&&c->cancel(c->cancel_ctx)){fail_res(res,0,"UPDATE:CANCELED");return -1;}
        if(c->is_tls){
            int n=mbedtls_ssl_write(&c->ssl,data+sent,len-sent);
            if(n>0){sent+=(size_t)n;continue;}
            if(n==MBEDTLS_ERR_SSL_WANT_WRITE){
                int w=conn_poll_wait(c,POLLOUT,(int)c->default_timeout_ms);
                if(w>0)continue;
                fail_res(res,0,c->canceled?"UPDATE:CANCELED":(w==0?"NET:TIMEOUT":"NET:SEND"));
                return -1;
            }
            if(n==MBEDTLS_ERR_SSL_WANT_READ||n==MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET)continue;
            fail_res(res,0,c->canceled?"UPDATE:CANCELED":"NET:SEND");
            return -1;
        }else{
            ssize_t n=send(c->fd,data+sent,len-sent,0);
            if(n>0){sent+=(size_t)n;continue;}
            if(n<0&&(errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR)){
                int w=conn_poll_wait(c,POLLOUT,(int)c->default_timeout_ms);
                if(w>0)continue;
                fail_res(res,0,c->canceled?"UPDATE:CANCELED":(w==0?"NET:TIMEOUT":"NET:SEND"));
                return -1;
            }
            fail_res(res,0,"NET:SEND");
            return -1;
        }
    }
    return 0;
}

static int conn_read_raw(http_conn_t* c,unsigned char* out,size_t cap,int* eof,trofy_http_result_t* res,long status) {
    *eof=0;
    for(;;){
        if(c->cancel&&c->cancel(c->cancel_ctx)){fail_res(res,status,"UPDATE:CANCELED");return -1;}
        if(c->is_tls){
            int n=mbedtls_ssl_read(&c->ssl,out,cap);
            if(n>0)return n;
            if(n==0||n==MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY){*eof=1;return 0;}
            if(n==MBEDTLS_ERR_SSL_WANT_READ||n==MBEDTLS_ERR_SSL_ASYNC_IN_PROGRESS
               ||n==MBEDTLS_ERR_SSL_CRYPTO_IN_PROGRESS||n==MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET){
                continue;
            }
            if(n==MBEDTLS_ERR_SSL_WANT_WRITE){
                int w=conn_poll_wait(c,POLLOUT,(int)c->default_timeout_ms);
                if(w>0)continue;
                fail_res(res,status,c->canceled?"UPDATE:CANCELED":(w==0?"NET:TIMEOUT":"NET:READ"));
                return -1;
            }
            if(c->canceled)fail_res(res,status,"UPDATE:CANCELED");
            else if(n==MBEDTLS_ERR_SSL_TIMEOUT)fail_res(res,status,"NET:TIMEOUT");
            else fail_res(res,status,"NET:READ");
            return -1;
        }else{
            int n=bio_recv_timeout_cb(c,out,cap,c->default_timeout_ms);
            if(n>0)return n;
            if(n==0){*eof=1;return 0;}
            if(n==MBEDTLS_ERR_SSL_TIMEOUT){fail_res(res,status,"NET:TIMEOUT");return -1;}
            fail_res(res,status,c->canceled?"UPDATE:CANCELED":"NET:READ");
            return -1;
        }
    }
}

/* ---- Unified HTTP/1.1 + Redirect + Chunked Stream ------------------------- */

typedef struct {
    http_conn_t conn;
    long status;
    long long content_length;
    int chunked;
    unsigned char* prebuf;
    size_t prebuf_cap;
    size_t prebuf_off;
    size_t prebuf_len;
    // Chunked decoder state: 0=size line, 1=chunk data, 2=CRLF after chunk, 3=done
    int chunk_state;
    long long chunk_rem;
    int crlf_pos;
    char line_buf[64];
    size_t line_len;
} http_stream_t;

static void stream_close(http_stream_t* s) {
    if(!s)return;
    conn_close(&s->conn);
    free(s->prebuf);
    s->prebuf=NULL;
    s->prebuf_cap=s->prebuf_off=s->prebuf_len=0;
}

static int resolve_redirect_url(const char* base,const char* loc,char* out,size_t out_sz) {
    if(!loc||!loc[0])return -1;
    size_t loc_len=strlen(loc);
    if(strncmp(loc,"https://",8)==0||strncmp(loc,"http://",7)==0){
        if(loc_len>=out_sz)return -1;
        memcpy(out,loc,loc_len+1);
        return 0;
    }
    if(loc[0]=='/'&&loc[1]!='/'){
        const char* sep=strstr(base,"://");
        if(!sep)return -1;
        const char* p=sep+3;
        while(*p&&*p!='/'&&*p!='?'&&*p!='#')p++;
        size_t origin_len=(size_t)(p-base);
        if(origin_len>=out_sz||loc_len>=out_sz-origin_len)return -1;
        memcpy(out,base,origin_len);
        memcpy(out+origin_len,loc,loc_len+1);
        return 0;
    }
    return -1;
}

static int ci_contains(const char* hay,size_t hlen,const char* needle) {
    size_t nlen=strlen(needle);
    if(hlen<nlen)return 0;
    for(size_t i=0;i+nlen<=hlen;i++){
        if(eq_nocase(hay+i,nlen,needle))return 1;
    }
    return 0;
}

static int http_open_stream(http_stream_t* s,const char* start_url,const char* user_agent,
                            unsigned int recv_timeout_ms,trofy_http_cancel_fn cancel,void* cancel_ctx,
                            trofy_http_result_t* res) {
    memset(s,0,sizeof(*s));
    s->conn.fd=-1;
    s->content_length=-1;
#ifdef TROFY_UPDATER_TEST
    const int allow_loopback=1;
#else
    const int allow_loopback=0;
#endif

    char current[TROFY_MAX_URL_LEN];
    if(strlen(start_url)>=sizeof(current)){fail_res(res,0,"NET:URL");return -1;}
    snprintf(current,sizeof(current),"%s",start_url);

    for(int hop=0;hop<5;hop++){
        if(!trofy_is_allowed_update_url(current,allow_loopback)){
            fail_res(res,0,"NET:HOST_BLOCKED");
            return -1;
        }
        const char* host_ptr=NULL;const char* path_ptr="/";
        size_t hlen=0;int is_https=0,port=0;
        if(!parse_url(current,&host_ptr,&hlen,&is_https,&port,&path_ptr)||hlen>=256){
            fail_res(res,0,"NET:URL");
            return -1;
        }
        char host[256];
        memcpy(host,host_ptr,hlen);host[hlen]='\0';
        int default_port=is_https?443:80;
        char host_hdr[280];
        if(port==default_port)snprintf(host_hdr,sizeof(host_hdr),"%s",host);
        else snprintf(host_hdr,sizeof(host_hdr),"%s:%d",host,port);

        if(conn_open(&s->conn,host,port,is_https,recv_timeout_ms,cancel,cancel_ctx,res)!=0){
            conn_close(&s->conn);
            return -1;
        }

        size_t req_cap=strlen(path_ptr)+strlen(host_hdr)+256;
        char* req=(char*)malloc(req_cap);
        if(!req){conn_close(&s->conn);fail_res(res,0,"NET:MEM");return -1;}
        int rlen=snprintf(req,req_cap,
            "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: %s\r\nAccept: */*\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n",
            path_ptr,host_hdr,user_agent?user_agent:"PlayHub-PS5/0.1");
        if(rlen<=0||(size_t)rlen>=req_cap){
            free(req);conn_close(&s->conn);fail_res(res,0,"NET:URL");return -1;
        }
        int wr=conn_write_all(&s->conn,(const unsigned char*)req,(size_t)rlen,res);
        free(req);
        if(wr!=0){conn_close(&s->conn);return -1;}

        unsigned char* hdr=(unsigned char*)malloc(TROFY_MAX_HDR_BYTES+1);
        if(!hdr){conn_close(&s->conn);fail_res(res,0,"NET:MEM");return -1;}
        size_t have=0;
        char* end=NULL;
        while(have<TROFY_MAX_HDR_BYTES){
            int eof=0;
            int n=conn_read_raw(&s->conn,hdr+have,TROFY_MAX_HDR_BYTES-have,&eof,res,0);
            if(n<0){free(hdr);conn_close(&s->conn);return -1;}
            if(n==0||eof)break;
            have+=(size_t)n;
            hdr[have]='\0';
            end=strstr((char*)hdr,"\r\n\r\n");
            if(end)break;
        }
        if(!end){
            free(hdr);conn_close(&s->conn);
            fail_res(res,0,have>=TROFY_MAX_HDR_BYTES?"NET:HDR_TOO_LARGE":"NET:HEADERS");
            return -1;
        }

        long status=0;
        if(sscanf((char*)hdr,"HTTP/%*d.%*d %ld",&status)!=1){
            free(hdr);conn_close(&s->conn);fail_res(res,0,"NET:STATUS");return -1;
        }
        long long clen=-1;
        int chunked=0;
        char location[TROFY_MAX_URL_LEN]="";
        for(char* line=strstr((char*)hdr,"\r\n");line&&line<end;){
            line+=2;
            char* next=strstr(line,"\r\n");
            size_t llen=(next&&next<=end)?(size_t)(next-line):(size_t)(end-line);
            while(llen&&(line[llen-1]==' '||line[llen-1]=='\t'))llen--;
            if(llen>15&&strncasecmp(line,"Content-Length:",15)==0){
                const char* v=line+15;
                while(v<line+llen&&(*v==' '||*v=='\t'))v++;
                if(v<line+llen&&*v>='0'&&*v<='9')clen=strtoll(v,NULL,10);
            }else if(llen>18&&strncasecmp(line,"Transfer-Encoding:",18)==0){
                const char* v=line+18;size_t vlen=llen-18;
                if(ci_contains(v,vlen,"chunked"))chunked=1;
            }else if(llen>9&&strncasecmp(line,"Location:",9)==0){
                const char* v=line+9;size_t vlen=llen-9;
                while(vlen&&(*v==' '||*v=='\t')){v++;vlen--;}
                if(vlen>0&&vlen<sizeof(location))snprintf(location,sizeof(location),"%.*s",(int)vlen,v);
            }
            line=next;
        }

        if(status>=300&&status<400&&location[0]){
            char next_url[TROFY_MAX_URL_LEN];
            int r_ok=resolve_redirect_url(current,location,next_url,sizeof(next_url));
            free(hdr);
            conn_close(&s->conn);
            if(r_ok!=0){fail_res(res,status,"NET:REDIRECT");return -1;}
            memcpy(current,next_url,strlen(next_url)+1);
            continue;
        }
        if(status<200||status>=300){
            char msg[64];
            snprintf(msg,sizeof(msg),"NET:HTTP:%ld",status);
            free(hdr);
            conn_close(&s->conn);
            fail_res(res,status,msg);
            return -1;
        }

        size_t hdr_bytes=(size_t)(end+4-(char*)hdr);
        size_t rem=have-hdr_bytes;
        if(rem>0){
            memmove(hdr,end+4,rem);
            s->prebuf=hdr;
            s->prebuf_cap=TROFY_MAX_HDR_BYTES+1;
            s->prebuf_off=0;
            s->prebuf_len=rem;
        }else{
            free(hdr);
        }
        s->status=status;
        s->content_length=chunked?-1:clen;
        s->chunked=chunked;
        if(res){res->ok=1;res->http_status=status;res->error[0]='\0';}
        return 0;
    }

    fail_res(res,0,"NET:REDIRECTS");
    return -1;
}

static int stream_pull_raw(http_stream_t* s,unsigned char* out,size_t cap,int* eof,trofy_http_result_t* res) {
    if(s->prebuf&&s->prebuf_off<s->prebuf_len){
        size_t avail=s->prebuf_len-s->prebuf_off;
        size_t take=(avail<cap)?avail:cap;
        memcpy(out,s->prebuf+s->prebuf_off,take);
        s->prebuf_off+=take;
        if(s->prebuf_off==s->prebuf_len){
            free(s->prebuf);
            s->prebuf=NULL;
            s->prebuf_cap=s->prebuf_off=s->prebuf_len=0;
        }
        *eof=0;
        return (int)take;
    }
    return conn_read_raw(&s->conn,out,cap,eof,res,s->status);
}

static int parse_chunk_size_line(const char* line,long long* out_sz) {
    if(!line[0])return -1;
    long long v=0;
    int digits=0;
    for(const char* p=line;*p&&*p!=';';p++){
        unsigned char c=(unsigned char)*p;
        if(c==' '||c=='\t'){if(digits)break;continue;}
        int d=-1;
        if(c>='0'&&c<='9')d=c-'0';
        else if(c>='a'&&c<='f')d=10+(c-'a');
        else if(c>='A'&&c<='F')d=10+(c-'A');
        else return -1;
        if(v>(0x7fffffffffffffffLL-15)/16)return -1;
        v=v*16+d;
        digits=1;
    }
    if(!digits)return -1;
    *out_sz=v;
    return 0;
}

static int stream_read_body(http_stream_t* s,unsigned char* out,size_t cap,int* out_eof,trofy_http_result_t* res) {
    *out_eof=0;
    if(!s->chunked){
        return stream_pull_raw(s,out,cap,out_eof,res);
    }
    if(s->chunk_state==3){*out_eof=1;return 0;}
    size_t written=0;
    while(written<cap){
        if(s->chunk_state==1&&s->chunk_rem>0){
            size_t want=cap-written;
            if((long long)want>s->chunk_rem)want=(size_t)s->chunk_rem;
            int eof=0;
            int n=stream_pull_raw(s,out+written,want,&eof,res);
            if(n<0)return -1;
            if(n==0||eof){fail_res(res,s->status,"NET:TRUNCATED");return -1;}
            written+=(size_t)n;
            s->chunk_rem-=n;
            if(s->chunk_rem==0){s->chunk_state=2;s->crlf_pos=0;}
            continue;
        }
        if(written>0&&(!s->prebuf||s->prebuf_off>=s->prebuf_len))return (int)written;

        unsigned char byte=0;
        int eof=0;
        int n=stream_pull_raw(s,&byte,1,&eof,res);
        if(n<0)return -1;
        if(n==0||eof){
            if(s->chunk_state==0&&s->line_len==0&&written>0)break;
            fail_res(res,s->status,"NET:TRUNCATED");
            return -1;
        }
        if(s->chunk_state==2){
            if(s->crlf_pos==0&&byte=='\r'){s->crlf_pos=1;continue;}
            if(byte=='\n'){s->chunk_state=0;s->line_len=0;continue;}
            fail_res(res,s->status,"NET:CHUNKED");
            return -1;
        }
        if(byte=='\r')continue;
        if(byte=='\n'){
            s->line_buf[s->line_len]='\0';
            long long csz=0;
            if(parse_chunk_size_line(s->line_buf,&csz)!=0){
                fail_res(res,s->status,"NET:CHUNKED");
                return -1;
            }
            s->line_len=0;
            if(csz==0){
                s->chunk_state=3;
                *out_eof=1;
                return (int)written;
            }
            s->chunk_rem=csz;
            s->chunk_state=1;
            continue;
        }
        if(s->line_len+1>=sizeof(s->line_buf)){
            fail_res(res,s->status,"NET:CHUNKED");
            return -1;
        }
        s->line_buf[s->line_len++]=(char)byte;
    }
    return (int)written;
}

int trofy_update_http_get(const char* url,const char* user_agent,char** out_body,size_t* out_len,
                          size_t max_bytes,trofy_http_result_t* result) {
    if(result)memset(result,0,sizeof(*result));
    if(out_body)*out_body=NULL;
    if(out_len)*out_len=0;
    if(!max_bytes||max_bytes>1024*1024){fail_res(result,0,"NET:LIMIT");return -1;}

    http_stream_t s;
    if(http_open_stream(&s,url,user_agent,TROFY_CHECK_RECV_TIMEOUT_MS,NULL,NULL,result)!=0){
        stream_close(&s);
        return -1;
    }
    if(s.content_length>=0&&(size_t)s.content_length>max_bytes){
        stream_close(&s);
        fail_res(result,s.status,"NET:TOO_LARGE");
        return -1;
    }
    char* buf=(char*)malloc(max_bytes+2);
    if(!buf){stream_close(&s);fail_res(result,s.status,"NET:MEM");return -1;}
    size_t off=0;
    int err=0;
    for(;;){
        size_t avail=(off<max_bytes)?(max_bytes-off):1;
        int eof=0;
        int n=stream_read_body(&s,(unsigned char*)buf+off,avail,&eof,result);
        if(n<0){err=1;break;}
        off+=(size_t)n;
        if(off>max_bytes){err=1;fail_res(result,s.status,"NET:TOO_LARGE");break;}
        if(eof||n==0)break;
    }
    long long expected=s.content_length;
    long status=s.status;
    stream_close(&s);
    if(err||(expected>=0&&(long long)off!=expected)){
        free(buf);
        if(!err)fail_res(result,status,"NET:TRUNCATED");
        return -1;
    }
    buf[off]='\0';
    if(out_body)*out_body=buf;else free(buf);
    if(out_len)*out_len=off;
    if(result){result->ok=1;result->http_status=status;result->bytes=(long long)off;}
    return 0;
}

int trofy_update_http_download(const char* url,const char* user_agent,trofy_http_write_fn writer,void* writer_ctx,
                               trofy_http_progress_fn progress,void* progress_ctx,
                               trofy_http_cancel_fn cancel,void* cancel_ctx,trofy_http_result_t* result) {
    if(result)memset(result,0,sizeof(*result));
    if(!writer){fail_res(result,0,"NET:ARG");return -1;}

    http_stream_t s;
    if(http_open_stream(&s,url,user_agent,TROFY_DL_RECV_TIMEOUT_MS,cancel,cancel_ctx,result)!=0){
        stream_close(&s);
        return -1;
    }
    unsigned char* chunk=(unsigned char*)malloc(131072);
    if(!chunk){stream_close(&s);fail_res(result,s.status,"NET:MEM");return -1;}

    long long total=s.content_length;
    long status=s.status;
    long long loaded=0;
    long long last_prog=now_ms();
    int failed=0;

    for(;;){
        if(cancel&&cancel(cancel_ctx)){fail_res(result,status,"UPDATE:CANCELED");failed=1;break;}
        int eof=0;
        int n=stream_read_body(&s,chunk,131072,&eof,result);
        if(n<0){failed=1;break;}
        if(n>0){
            if(writer(writer_ctx,chunk,(size_t)n)!=0){fail_res(result,status,"DISK:WRITE");failed=1;break;}
            loaded+=(long long)n;
            long long t=now_ms();
            if(progress&&t-last_prog>=150){progress(loaded,total,progress_ctx);last_prog=t;}
        }
        if(eof||n==0)break;
    }
    free(chunk);
    stream_close(&s);
    if(failed)return -1;
    if(total>=0&&loaded!=total){fail_res(result,status,"NET:TRUNCATED");return -1;}
    if(progress)progress(loaded,total,progress_ctx);
    if(result){result->ok=1;result->http_status=status;result->bytes=loaded;}
    return 0;
}

static int is_allowed_shadowmount_path(const char* path) {
    if(!path)return 0;
    return strcmp(path,"/api/v1/games/unmount")==0
        || strcmp(path,"/api/v1/scan")==0
        || strcmp(path,"/api/v1/games/mount")==0
        || strcmp(path,"/api/v1/games/info")==0
        || strcmp(path,"/api/v1/images")==0;
}

int trofy_shadowmount_request(const char* path,const char* json_body,unsigned int timeout_ms,long* out_status,
                              char** out_body,size_t* out_len) {
    if(out_status)*out_status=0;
    if(out_body)*out_body=NULL;
    if(out_len)*out_len=0;
    if(!is_allowed_shadowmount_path(path))return -1;
    const char* body=json_body?json_body:"{}";
    size_t blen=strlen(body);
    if(blen>256)return -1;

    int port=10101;
#ifdef TROFY_UPDATER_TEST
    const char* env_port=getenv("TROFY_TEST_SHADOWMOUNT_PORT");
    if(!env_port||!env_port[0])return -1;
    port=atoi(env_port);
    if(port<=0||port>65535)return -1;
#endif
    if(timeout_ms<200)timeout_ms=200;
    if(timeout_ms>10000)timeout_ms=10000;

    http_conn_t c;
    trofy_http_result_t res;
    memset(&res,0,sizeof(res));
    if(conn_open(&c,"127.0.0.1",port,0,timeout_ms,NULL,NULL,&res)!=0){
        conn_close(&c);
        return -1;
    }

    char req[768];
    int rlen=snprintf(req,sizeof(req),
        "POST %s HTTP/1.1\r\n"
        "Host: 127.0.0.1:%d\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: %zu\r\n"
        "Connection: close\r\n"
        "\r\n%s",
        path,port,blen,body);
    if(rlen<=0||(size_t)rlen>=sizeof(req)){
        conn_close(&c);
        return -1;
    }
    if(conn_write_all(&c,(const unsigned char*)req,(size_t)rlen,&res)!=0){
        conn_close(&c);
        return -1;
    }

    size_t cap=out_body?16384:1024;
    const size_t max_cap=512*1024;
    unsigned char* buf=(unsigned char*)malloc(cap+1);
    if(!buf){conn_close(&c);return -1;}
    size_t have=0;
    for(;;){
        if(have==cap){
            if(!out_body||cap>=max_cap)break;
            size_t next_cap=cap*2>max_cap?max_cap:cap*2;
            unsigned char* grown=(unsigned char*)realloc(buf,next_cap+1);
            if(!grown){free(buf);conn_close(&c);return -1;}
            buf=grown;cap=next_cap;
        }
        int eof=0;
        int n=conn_read_raw(&c,buf+have,cap-have,&eof,&res,0);
        if(n<=0||eof){
            if(n>0)have+=(size_t)n;
            break;
        }
        have+=(size_t)n;
        buf[have]='\0';
        if(!out_body&&strstr((char*)buf,"\r\n"))break;
    }
    conn_close(&c);
    if(!have){free(buf);return -1;}
    buf[have]='\0';
    long status=0;
    if(sscanf((char*)buf,"HTTP/%*d.%*d %ld",&status)!=1){free(buf);return -1;}
    if(out_status)*out_status=status;
    if(out_body){
        char* body_pos=strstr((char*)buf,"\r\n\r\n");
        if(body_pos){
            body_pos+=4;
            size_t body_len=have-(size_t)(body_pos-(char*)buf);
            char* copy=(char*)malloc(body_len+1);
            if(copy){
                memcpy(copy,body_pos,body_len);
                copy[body_len]='\0';
                *out_body=copy;
                if(out_len)*out_len=body_len;
            }
        }
    }
    free(buf);
    return (status>=200&&status<300)?0:-1;
}

int trofy_shadowmount_post(const char* path,const char* json_body,unsigned int timeout_ms,long* out_status) {
    return trofy_shadowmount_request(path,json_body,timeout_ms,out_status,NULL,NULL);
}

void trofy_stop_local_web(void) {
    struct ifaddrs* list=NULL;
    if(getifaddrs(&list)!=0||!list)return;
    for(struct ifaddrs* item=list;item;item=item->ifa_next){
        if(!item->ifa_addr||item->ifa_addr->sa_family!=AF_INET||!(item->ifa_flags&IFF_UP)||(item->ifa_flags&IFF_LOOPBACK))continue;
        uint32_t saddr=((const struct sockaddr_in*)item->ifa_addr)->sin_addr.s_addr;
        uint32_t ip=ntohl(saddr);
        int priv=((ip&0xff000000u)==0x0a000000u)||((ip&0xfff00000u)==0xac100000u)||((ip&0xffff0000u)==0xc0a80000u);
        if(!priv)continue;
        int s=socket(AF_INET,SOCK_STREAM,0);
        if(s<0)continue;
        int flags=fcntl(s,F_GETFL,0);
        if(flags>=0)(void)fcntl(s,F_SETFL,flags|O_NONBLOCK);
        struct sockaddr_in dst;
        memset(&dst,0,sizeof(dst));
        dst.sin_family=AF_INET;
        dst.sin_port=htons(9111);
        dst.sin_addr.s_addr=saddr;
        int connected=(connect(s,(const struct sockaddr*)&dst,sizeof(dst))==0);
        if(!connected&&errno==EINPROGRESS){
            struct pollfd p;
            p.fd=s;p.events=POLLOUT;p.revents=0;
            int err=0;socklen_t len=sizeof(err);
            if(poll(&p,1,200)>0&&getsockopt(s,SOL_SOCKET,SO_ERROR,&err,&len)==0&&err==0)connected=1;
        }
        if(connected){
            static const char req[]="POST /internal/stop HTTP/1.1\r\nHost: localhost\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            (void)send(s,req,sizeof(req)-1,0);
            struct pollfd pr;
            pr.fd=s;pr.events=POLLIN;pr.revents=0;
            if(poll(&pr,1,250)>0){char buf[64];(void)recv(s,buf,sizeof(buf),0);}
        }
        close(s);
    }
    freeifaddrs(list);
}
