// Host transport/flash doubles; use the production handler and Lua parser.
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdlib.h>
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NVS_NOT_FOUND 2
#define NVS_READWRITE 1
#define NVS_READONLY 0
typedef int esp_err_t, nvs_handle_t, httpd_handle_t;
enum { HTTP_GET, HTTP_POST, HTTP_PUT, HTTP_DELETE };
typedef struct {int method; const char *uri; size_t content_len; const char *data;} httpd_req_t;
typedef struct {const char *uri; int method; int (*handler)(httpd_req_t *);} httpd_uri_t;
static int status;
static char response[8192];
static const char *marker;
static int registered;
static bool denied;
static int httpd_register_uri_handler(int s,const httpd_uri_t *u){assert(u->handler);registered++;return 0;}
static int is_network_allowed(httpd_req_t *r){return denied ? ESP_FAIL : ESP_OK;}
static int httpd_req_get_hdr_value_str(httpd_req_t *r,const char *k,char *v,size_t n){
    assert(!strcmp(k,"X-Forge-Plugins"));
    return !marker || snprintf(v,n,"%s",marker)>=(int)n ? -1 : 0;
}
static int httpd_resp_set_status(httpd_req_t *r,const char *s){status=atoi(s);return 0;}
static int httpd_resp_set_type(httpd_req_t *r,const char *s){return 0;}
static int httpd_resp_sendstr(httpd_req_t *r,const char *s){assert(strlen(s)<sizeof response);strcpy(response,s);return 0;}
static int httpd_req_recv(httpd_req_t *r,char *p,size_t n){if(n>3)n=3;memcpy(p,r->data,n);r->data+=n;return n;}
static unsigned char store[8][9000];
static size_t sizes[8];
static int init_calls, data_erased, forgotten;
void plugin_runtime_forget(char key){assert(key >= '0' && key < '8'); forgotten++;}
static bool claimed;
static bool plugin_storage_claimed(void){return claimed;}
#include "plugin_runtime.h"
#include "plugin_validate.h"
const char *plugin_runtime_check(const char *source,size_t n){return plugin_syntax_problem(source,n);}
// Runtime double: remembers who was started or held
static char active[PLUGIN_RUN_MAX+1][ID_LIMIT+1];
static plugin_state_t active_state[PLUGIN_RUN_MAX+1];
static bool stuck;
static int find(const char *id){for(int i=0;i<PLUGIN_RUN_MAX;i++)if(!strcmp(active[i],id))return i;return -1;}
static bool activate(const plugin_record_t *r,plugin_state_t state){
    int i=find(r->id);if(i<0)i=find("");if(i<0)return false;
    strcpy(active[i],r->id);active_state[i]=state;return true;
}
bool plugin_runtime_start(char slot,const plugin_record_t *r,size_t n){assert(n&&slot>='0'&&slot<'8');return activate(r,PLUGIN_RUNNING);}
void plugin_runtime_hold(char slot,const plugin_record_t *r){activate(r,PLUGIN_HELD);}
bool plugin_runtime_stop(const char *id){int i=find(id);if(stuck)return false;if(i>=0)active[i][0]=0;return true;}
void plugin_runtime_status(const char *id,plugin_status_t *s){
    memset(s,0,sizeof *s);int i=find(id);if(i<0)return;
    s->state=active_state[i];s->memory=1234;
    for(;s->log_count<PLUGIN_LOG_LINES+1;s->log_count++)snprintf(s->log[s->log_count%PLUGIN_LOG_LINES],PLUGIN_LOG_WIDTH,"line %u",s->log_count);
}
static int plugin_storage_init(void){init_calls++;return 0;}
static int nvs_open_from_partition(const char *p,const char *ns,int mode,int *h){*h=strcmp(ns,"data")?1:2;return 0;}
static int nvs_commit(int h){return 0;}
static void nvs_close(int h){}
static int nvs_get_blob(int h,const char *key,void *out,size_t *n){int i=atoi(key);if(!sizes[i])return 2;assert(*n>=sizes[i]);*n=sizes[i];memcpy(out,store[i],*n);return 0;}
static int nvs_set_blob(int h,const char *key,const void *data,size_t n){int i=atoi(key);assert(n<=sizeof store[i]);memcpy(store[i],data,n);sizes[i]=n;return 0;}
static int nvs_erase_key(int h,const char *key){if(h==2){data_erased++;return ESP_ERR_NVS_NOT_FOUND;}sizes[atoi(key)]=0;return 0;}
// Signature double: accepts one text with one signature
#define HEX "0123456789abcdef"
#define SIGNATURE HEX HEX HEX HEX HEX HEX HEX HEX
#define SIGNED "forge-os plugin 1\nsigned\nTest\n1.0.0\n\n\nstats,net:ntfy.sh\nreturn 1"
static bool plugin_verify(const char *text,size_t n,const uint8_t *signature){
    for(int i=0;i<64;i++)if(signature[i]!=(uint8_t[]){0x01,0x23,0x45,0x67,0x89,0xab,0xcd,0xef}[i%8])return false;
    return n==sizeof SIGNED-1&&!memcmp(text,SIGNED,n);
}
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
static void signatures(void){
    static char signed_body[2048];
    #define WITH(perms,source,signature) (package(source,perms,perms),\
        snprintf(signed_body,sizeof signed_body,"%.*s,\"signature\":%s}",(int)strlen(body)-1,body,signature),signed_body)
    const char *bad[]={"null","1","\"\"","\"" SIGNATURE "0\"","\"g123456789abcdef" HEX HEX HEX HEX HEX HEX HEX "\"","\"1" SIGNATURE "\""};
    for(size_t i=0;i<sizeof bad/sizeof bad[0];i++)
        assert(call(HTTP_PUT,BASE "/signed",WITH(PERMS,"return 1",bad[i]))==422 && strstr(response,"invalid signature"));
    // It covers the id, the permissions and the source
    assert(call(HTTP_PUT,BASE "/other",WITH(PERMS,"return 1","\"" SIGNATURE "\""))==422);
    assert(call(HTTP_PUT,BASE "/signed",WITH("[\"stats\"]","return 1","\"" SIGNATURE "\""))==422);
    assert(call(HTTP_PUT,BASE "/signed",WITH(PERMS,"return 2","\"" SIGNATURE "\""))==422);
    assert(call(HTTP_PUT,BASE "/signed",WITH(PERMS,"return 1","\"" SIGNATURE "\""))==201);
    assert(call(HTTP_GET,BASE,"")==200 && strstr(response,"\"verified\":true"));
    assert(call(HTTP_POST,BASE "/signed/disable","")==200);
    assert(call(HTTP_GET,BASE,"")==200 && strstr(response,"\"verified\":true"));
    assert(call(HTTP_DELETE,BASE "/signed","")==200);
    assert(call(HTTP_PUT,BASE "/signed",package("return 1",PERMS,PERMS))==201);
    assert(call(HTTP_GET,BASE,"")==200 && strstr(response,"\"verified\":false"));
    assert(call(HTTP_DELETE,BASE "/signed","")==200);
}
static void running(void){
    assert(call(HTTP_PUT,BASE "/a",LUA("return 1"))==201 && data_erased && forgotten == data_erased);
    assert(call(HTTP_PUT,BASE "/b",LUA("return 1"))==201);
    assert(call(HTTP_PUT,BASE "/c",LUA("return 1"))==201);
    assert(call(HTTP_PUT,BASE "/net",package("return 1",PERMS,PERMS))==201);
    assert(call(HTTP_POST,BASE "/net/enable","")==409 && strstr(response,"can't provide"));
    assert(call(HTTP_POST,BASE "/a/enable","")==200 && find("a")>=0);
    assert(call(HTTP_POST,BASE "/a/enable","")==200);
    assert(call(HTTP_POST,BASE "/b/enable","")==200);
    assert(call(HTTP_POST,BASE "/c/enable","")==409 && strstr(response,"already enabled"));
    assert(call(HTTP_GET,BASE,"")==200 && strstr(response,"\"running\":true,\"state\":\"running\",\"memory\":1234"));
    assert(strstr(response,"\"log\":[\"line 1\",") && strstr(response,"\"line 8\"]") && !strstr(response,"line 0"));

    // Nothing changes if the plugin can't be stopped
    stuck=true;
    assert(call(HTTP_POST,BASE "/a/disable","")==503 && call(HTTP_DELETE,BASE "/a","")==503);
    stuck=false;

    // Reboot: only a claimed storage is touched, and only enabled plugins start
    memset(active,0,sizeof active);
    plugin_autostart(false);
    assert(find("a")<0);
    claimed=true;
    plugin_autostart(true);
    assert(find("a")>=0 && find("b")>=0 && active_state[find("a")]==PLUGIN_HELD);
    assert(call(HTTP_GET,BASE,"")==200 && strstr(response,"\"running\":false,\"state\":\"held\""));
    assert(call(HTTP_POST,BASE "/a/enable","")==200 && active_state[find("a")]==PLUGIN_RUNNING);

    assert(call(HTTP_POST,BASE "/a/disable","")==200 && find("a")<0);
    assert(call(HTTP_POST,BASE "/c/enable","")==200);
    const char *ids[]={"a","b","c","net"};
    for(int i=0;i<4;i++){char path[64];snprintf(path,sizeof path,BASE "/%s",ids[i]);assert(call(HTTP_DELETE,path,"")==200);}
    assert(find("b")<0 && find("c")<0);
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
    assert(call(HTTP_GET,BASE,"")==403);
    marker="12";
    assert(call(HTTP_PUT,BASE "/test",LUA("return 1"))==403);
    marker="1";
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
    signatures();
    running();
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
