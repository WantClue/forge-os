// Host transport/flash doubles; use the production handler and Lua parser.
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdlib.h>
#define CONFIG_FORGE_PLUGIN_TOKEN "012345678901234567890123456789ab"
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NVS_NOT_FOUND 2
#define NVS_READWRITE 1
typedef int esp_err_t, nvs_handle_t, httpd_handle_t;
enum { HTTP_GET, HTTP_POST, HTTP_PUT, HTTP_DELETE };
typedef struct {int method; const char *uri; size_t content_len; const char *data;} httpd_req_t;
typedef struct {const char *uri; int method; int (*handler)(httpd_req_t *);} httpd_uri_t;
static int status;
static char response[8192];
static const char *token = "";
static int registered;
static bool denied;
static int httpd_register_uri_handler(int s,const httpd_uri_t *u){assert(u->handler);registered++;return 0;}
static int is_network_allowed(httpd_req_t *r){return denied ? ESP_FAIL : ESP_OK;}
static int httpd_req_get_hdr_value_str(httpd_req_t *r,const char *k,char *v,size_t n){
    assert(!strcmp(k,"X-Forge-Token"));
    return snprintf(v,n,"%s",token)>=(int)n?-1:0;
}
static int httpd_resp_set_status(httpd_req_t *r,const char *s){status=atoi(s);return 0;}
static int httpd_resp_set_type(httpd_req_t *r,const char *s){return 0;}
static int httpd_resp_sendstr(httpd_req_t *r,const char *s){assert(strlen(s)<sizeof response);strcpy(response,s);return 0;}
static int httpd_req_recv(httpd_req_t *r,char *p,size_t n){if(n>3)n=3;memcpy(p,r->data,n);r->data+=n;return n;}
static unsigned char store[8][9000];
static size_t sizes[8];
static int init_calls;
static int plugin_storage_init(void){init_calls++;return 0;}
static int nvs_open_from_partition(const char *p,const char *ns,int mode,int *h){*h=1;return 0;}
static int nvs_commit(int h){return 0;}
static void nvs_close(int h){}
static int nvs_get_blob(int h,const char *key,void *out,size_t *n){int i=atoi(key);if(!sizes[i])return 2;assert(*n>=sizes[i]);*n=sizes[i];memcpy(out,store[i],*n);return 0;}
static int nvs_set_blob(int h,const char *key,const void *data,size_t n){int i=atoi(key);assert(n<=sizeof store[i]);memcpy(store[i],data,n);sizes[i]=n;return 0;}
static int nvs_erase_key(int h,const char *key){sizes[atoi(key)]=0;return 0;}
#include "plugin_api.c"
static int call(int method,const char *uri,const char *body){
    httpd_req_t r={method,uri,strlen(body),body};status=0;response[0]=0;plugin_request(&r);return status;
}
#define BASE "/api/plugins"
#define PERMS "[\"stats\",\"net:ntfy.sh\"]"
static char body[32768];
// source is inserted as is, so it must already be escaped for JSON
static const char *package(const char *source,const char *perms,const char *approved){
    snprintf(body,sizeof body,"{\"manifest\":{\"name\":\"Test\",\"version\":\"1.0.0\",\"permissions\":%s},"
        "\"approved\":%s,\"source\":\"%s\"}",perms,approved,source);
    return body;
}
#define LUA(source) package(source,"[]","[]")
static void grants(void){
    const char *bad[]={"null","{}","[1]","[\"root\"]","[\"stats\",\"stats\"]","[\"net:\"]","[\"net:localhost\"]",
        "[\"net:10.0.0.1\"]","[\"net:NTFY.sh\"]","[\"net:a..sh\"]","[\"net:-a.sh\"]","[\"net:a-.sh\"]","[\"net:ntfy.sh/x\"]",
        "[\"net:ntfy.sh:80\"]","[\"net:a@ntfy.sh\"]","[\"net:ntfy.sh.\"]","[\"net:ntfy.sh\",\"net:ntfy.sh\"]",
        "[\"net:a.sh\",\"net:b.sh\",\"net:c.sh\",\"net:d.sh\",\"net:e.sh\"]"};
    for(size_t i=0;i<sizeof bad/sizeof bad[0];i++)
        assert(call(HTTP_PUT,BASE "/test",package("return 1",bad[i],bad[i]))==422);
    // Everything asked for has to be approved, and nothing else
    assert(call(HTTP_PUT,BASE "/test",package("return 1",PERMS,"[]"))==422 && strstr(response,"not approved"));
    assert(call(HTTP_PUT,BASE "/test",package("return 1",PERMS,"null"))==422);
    assert(call(HTTP_PUT,BASE "/test",package("return 1","[\"stats\"]",PERMS))==422);
    assert(call(HTTP_PUT,BASE "/test",package("return 1",PERMS,PERMS))==201);
    assert(call(HTTP_GET,BASE,"")==200 && strstr(response,"\"permissions\":" PERMS));
    assert(strstr(response,"\"name\":\"Test\",\"version\":\"1.0.0\""));
    assert(call(HTTP_DELETE,BASE "/test","")==200);
}
static void version_1(void){
    const char old[]="\1\1old"; // version, enabled, id
    memset(store[3],0,sizeof store[3]);
    memcpy(store[3],old,sizeof old);
    memcpy(store[3]+27,"return 1",8);
    sizes[3]=27+8;
    assert(call(HTTP_GET,BASE,"")==200 && strstr(response,"\"id\":\"old\",\"enabled\":true"));
    assert(strstr(response,"\"bytes\":8,\"name\":\"old\"") && strstr(response,"\"permissions\":[]"));
    assert(call(HTTP_POST,BASE "/old/disable","")==200);
    assert(store[3][0]==2 && sizes[3]==530+8 && !memcmp(store[3]+530,"return 1",8));
    assert(call(HTTP_GET,BASE,"")==200 && strstr(response,"\"id\":\"old\",\"enabled\":false"));
    assert(call(HTTP_DELETE,BASE "/old","")==200);
}
int main(void){
    assert(plugin_register(1)==0);
    assert(registered==4);
    assert(call(HTTP_GET,BASE,"")==401);
    token=CONFIG_FORGE_PLUGIN_TOKEN "x";
    assert(call(HTTP_PUT,BASE "/test",LUA("return 1"))==401);
    token=CONFIG_FORGE_PLUGIN_TOKEN;
    denied=true;
    assert(call(HTTP_GET,BASE,"")==401);
    denied=false;
    assert(init_calls==0);
    assert(call(HTTP_GET,BASE,"")==200 && !strcmp(response,"[]"));
    assert(call(HTTP_POST,BASE "/validate",LUA("return 1"))==200);
    assert(call(HTTP_POST,BASE "/validate",LUA("\033Lua"))==422);
    assert(call(HTTP_POST,BASE "/validate",LUA("return (((((((((((((((((((((((((1)))))))))))))))))))))))))"))==422);
    assert(call(HTTP_PUT,BASE "/test","")==400);
    assert(call(HTTP_PUT,BASE "/test","return 1")==400);
    assert(call(HTTP_PUT,BASE "/test","[[[[[[[[1]]]]]]]]")==400);
    assert(call(HTTP_PUT,BASE "/test","{}")==422);
    assert(call(HTTP_PUT,BASE "/test",LUA(""))==422);
    assert(call(HTTP_GET,BASE,"")==200 && !strcmp(response,"[]"));
    assert(call(HTTP_PUT,BASE "/../test",LUA("return 1"))==400);
    assert(call(HTTP_PUT,BASE "/test",LUA("local ="))==422);
    assert(call(HTTP_PUT,BASE "/test",LUA("while true do end"))==201);
    assert(call(HTTP_PUT,BASE "/test",LUA("return 1"))==409);
    assert(call(HTTP_GET,BASE,"")==200 && strstr(response,"\"enabled\":false"));
    assert(call(HTTP_POST,BASE "/test/enable","")==200);
    assert(call(HTTP_GET,BASE,"")==200 && strstr(response,"\"enabled\":true"));
    assert(call(HTTP_POST,BASE "/test/disable","")==200);
    assert(call(HTTP_GET,BASE,"")==200 && strstr(response,"\"enabled\":false"));
    assert(call(HTTP_DELETE,BASE "/test","")==200);
    assert(call(HTTP_DELETE,BASE "/test","")==404);
    assert(call(HTTP_GET,BASE,"")==200 && !strcmp(response,"[]"));
    grants();
    version_1();
    static char source[BODY_LIMIT + 1];
    memset(source,'x',sizeof source - 1);
    source[0]=source[1]='-';
    assert(call(HTTP_PUT,BASE "/big",LUA(source))==413);
    source[8193]=0;
    assert(call(HTTP_PUT,BASE "/big",LUA(source))==422);
    source[8192]=0;
    for (int i=0;i<8;i++) {
        char path[64];
        snprintf(path,sizeof(path),BASE "/slot%d",i);
        assert(call(HTTP_PUT,path,LUA(source))==201);
    }
    assert(call(HTTP_PUT,BASE "/extra",LUA(source))==507);
    assert(call(HTTP_DELETE,BASE "/slot1","")==200);
    assert(call(HTTP_PUT,BASE "/slot7",LUA(source))==409);
    assert(call(HTTP_PUT,BASE "/extra",LUA(source))==201);
    assert(call(HTTP_GET,BASE,"")==200 && strstr(response,"\"bytes\":8192"));
    assert(init_calls==1);
    puts("Plugin lifecycle passed");
}
