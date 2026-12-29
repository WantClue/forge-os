// Exercise the actual boot-time storage checks against a simulated flash tail.
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_PARTITION_TYPE_DATA 1
#define ESP_PARTITION_SUBTYPE_DATA_NVS 2
#define ESP_PARTITION_TYPE_ANY 255
#define ESP_PARTITION_SUBTYPE_ANY 255
#define PLUGIN_PARTITION "plugins"
typedef int esp_err_t;
typedef struct { const char *label; unsigned address, size, type, subtype; } esp_partition_t;
static esp_partition_t layout[] = {
    {"nvs",0x9000,0x6000,1,2},{"phy_init",0xf000,4096,1,1},
    {"factory",0x10000,0x400000,0,0},{"www",0x410000,0x300000,1,0x82},
    {"ota_0",0x710000,0x400000,0,16},{"ota_1",0xb10000,0x400000,0,17},
    {"otadata",0xf10000,8192,1,0},{"coredump",0xf12000,65536,1,3}
};
static unsigned char tail[132*1024];
static unsigned physical=0x1000000, logical=0x1000000;
static int mounts, writes, blocked, failed_read, mount_err;
static esp_partition_t dynamic[2];
static int count;
static int esp_flash_get_size(void *chip,uint32_t *s){*s=logical;return 0;}
static int esp_flash_read(void *chip,void *data,uint32_t off,uint32_t size){
    assert(off>=0xf22000 && off+size<=0xf43000); if(failed_read)return -1;
    memcpy(data,tail+off-0xf22000,size);return 0;
}
static int esp_flash_get_physical_size(void *chip,uint32_t *s){*s=physical;return 0;}
static const esp_partition_t *esp_partition_find_first(int t,int st,const char *label){
    for(int i=0;i<8;i++) if(!strcmp(label,layout[i].label))return &layout[i];
    for(int i=0;i<count;i++)if(!strcmp(label,dynamic[i].label))return &dynamic[i];
    return NULL;
}
static int esp_partition_register_external(void *chip,size_t off,size_t size,const char *label,int t,int st,const esp_partition_t **p){
    assert(!chip && count<2 && off>=0xf22000 && off+size<=0xf43000);
    if(blocked && off==0xf42000)return -1;
    dynamic[count]=(esp_partition_t){label,off,size,t,st};*p=&dynamic[count++];return 0;
}
static int esp_partition_read(const esp_partition_t *p,size_t off,void *data,size_t size){
    assert(off+size<=p->size); if(failed_read)return -1;
    memcpy(data,tail+p->address-0xf22000+off,size);return 0;
}
static int esp_partition_write(const esp_partition_t *p,size_t off,const void *data,size_t size){
    assert(p->address==0xf42000 && off+size<=p->size);writes++;
    memcpy(tail+0x20000+off,data,size);return 0;
}
static int nvs_flash_init_partition(const char *label){assert(!strcmp(label,"plugins"));mounts++;return mount_err;}
#include "plugin_storage.h"
static int boot(void){count=0;return plugin_storage_init();}
int main(void){
    memset(tail,255,sizeof tail);
    physical/=2;assert(boot()!=0);physical*=2;
    logical/=2;assert(boot()!=0);logical*=2;
    layout[6].address++;assert(boot()!=0);layout[6].address--;
    blocked=1;assert(boot()!=0);blocked=0;
    failed_read=1;assert(boot()!=0);failed_read=0;
    tail[131071]=0;assert(boot()!=0);tail[131071]=255;
    tail[sizeof tail-1]=0;assert(boot()!=0);tail[sizeof tail-1]=255;
    assert(!mounts && !writes && !plugin_storage_claimed());
    assert(boot()==0 && mounts==1 && writes==1 && plugin_storage_claimed());
    tail[23]=42;assert(boot()==0 && mounts==2 && writes==1 && tail[23]==42);
    mount_err=-1;assert(boot()!=0 && mounts==3 && writes==1);mount_err=0;
    tail[131072]^=1;assert(boot()!=0 && mounts==3 && writes==1);
    puts("Storage safety and simulated reboot passed");
}
