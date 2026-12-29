// Runs plugins in the production sandbox with a fake miner and clock.
#include <assert.h>
#include <stdlib.h>
#include "plugin_vm.h"
static int64_t clock_ms;
static int blinks, breaths;
static char last_log[128];
static int logs;
static int64_t now(void){return clock_ms;}
static void breathe(void){breaths++;}
static void log_line(plugin_vm_t *vm,const char *s){(void)vm;logs++;snprintf(last_log,sizeof last_log,"%s",s);}
static void stats(plugin_stats_t *s){s->hashrate=2475;s->temp=60;s->shares_accepted=7;}
static void blink(void){blinks++;}
static const plugin_host_t host={now,breathe,log_line,stats,blink};
static volatile bool stop;
static plugin_vm_t vm;
#define ALL (PLUGIN_CAPS_SUPPORTED)
static bool start(const char *source,uint16_t caps){
    plugin_vm_close(&vm);
    memset(&vm,0,sizeof vm);
    vm.host=&host;vm.caps=caps;vm.stop=&stop;
    logs=0;last_log[0]=0;
    return plugin_vm_open(&vm,source,strlen(source));
}
static bool start_file(const char *path,uint16_t caps){
    static char source[8193];
    FILE *f=fopen(path,"rb");assert(f);
    size_t n=fread(source,1,sizeof source-1,f);fclose(f);source[n]=0;
    return start(source,caps);
}
static bool fails(const char *source,const char *error){
    return !start(source,ALL) && strstr(vm.error,error);
}
int main(int argc,char **argv){
    // Runaway plugins end, also when they try to catch it
    assert(fails("while true do end","time limit") && breaths);
    assert(fails("while true do pcall(function() while true do end end) end","time limit"));
    assert(fails("local t={} while true do t[#t+1]={} end","not enough memory"));
    assert(fails("local s='x' while true do s=s..s end","not enough memory"));
    stop=true;assert(fails("while true do end","time limit"));stop=false;

    // Nothing that loads code, escapes the sandbox or blocks in C
    const char *missing[]={"load","loadstring","dofile","loadfile","require","print","collectgarbage","getmetatable",
        "setmetatable","rawset","rawget","xpcall","coroutine","debug","io","os","package","_G","utf8",
        "string.rep","string.match","string.gmatch","string.gsub","string.dump","('').rep","('').gsub","table.move"};
    for(size_t i=0;i<sizeof missing/sizeof missing[0];i++){
        char source[128];
        snprintf(source,sizeof source,"assert(%s == nil, 'reachable')",missing[i]);
        assert(start(source,ALL));
    }
    assert(start("assert(string.format('%d %s',42,'x')=='42 x' and ('abc'):upper()=='ABC' and math.floor(1.5)==1)\n"
        "assert(table.concat({1,2},',')=='1,2' and #table.pack(1,2)==2)\n"
        "local a,b=('hello.world'):find('.') assert(a==6 and b==6)\n"
        "assert(('abc'):find('z')==nil and ('abab'):find('ab',2)==3 and (''):find('')==1)\n"
        "local ok,e=pcall(error,'boom') assert(not ok and e=='boom')\n"
        "assert(select('#',pcall(function() return 1,2 end))==3)",ALL));
    assert(plugin_vm_idle(&vm));

    // Only approved functions exist
    assert(start("for _,k in ipairs({'stats','on_block','blink','load','save'}) do assert(forge[k]==nil) end\n"
        "assert(forge.log and forge.every)",0));
    assert(start("assert(forge.stats and forge.blink==nil and forge.save==nil)",PLUGIN_CAP_STATS));
    assert(!start("forge.blink()",PLUGIN_CAP_STATS) && !blinks);
    assert(start("local s=forge.stats() assert(s.hashrate==2475 and s.temp==60 and s.shares_accepted==7)",ALL));

    // Timers
    assert(start("local n=0 forge.every(2,function() n=n+1 forge.log('tick '..n) end)",0) && !plugin_vm_idle(&vm));
    assert(plugin_vm_tick(&vm) && !logs);
    clock_ms+=2000;assert(plugin_vm_tick(&vm) && plugin_vm_tick(&vm) && logs==1 && !strcmp(last_log,"tick 1"));
    clock_ms+=60000;assert(plugin_vm_tick(&vm) && plugin_vm_tick(&vm) && logs==2); // no catching up
    assert(fails("forge.every(0,function() end)","seconds"));
    assert(fails("for i=1,5 do forge.every(1,function() end) end","too many timers"));
    assert(start("forge.every(1,function() error('late') end)",0));
    clock_ms+=1000;assert(!plugin_vm_tick(&vm) && strstr(vm.error,"late"));
    assert(start("for i=1,100 do forge.log('x') end",0) && logs==VM_LOG_LINES_PER_CALL);

    // Blocks and storage
    assert(start("forge.on_block(function(n) forge.log('block '..n) end)",ALL));
    assert(plugin_vm_block(&vm,3) && !strcmp(last_log,"block 3"));
    assert(start("assert(forge.load()==nil) forge.save('a') assert(forge.load()=='a')",ALL));
    assert(vm.store_dirty && vm.store_len==1 && vm.store[0]=='a');
    assert(fails("local s='xxxxxxxx' for i=1,8 do s=s..s end forge.save(s)","longer than"));

    // The bundled examples
    assert(argc==3);
    assert(start_file(argv[2],PLUGIN_CAP_STATS|PLUGIN_CAP_STORAGE));
    assert(!strcmp(last_log,"Start number 1") && vm.store_dirty && vm.store_len==1 && vm.store[0]=='1');
    clock_ms+=30000;
    assert(plugin_vm_tick(&vm) && !strcmp(last_log,"2475 GH/s, 60.0 C, 0.0 W, 7 accepted, 0 rejected"));
    assert(start_file(argv[1],PLUGIN_CAP_BLOCKS|PLUGIN_CAP_LED));
    for(int i=0;i<10;i++){clock_ms+=1000;assert(plugin_vm_tick(&vm));}
    assert(blinks==5);
    assert(plugin_vm_block(&vm,1));
    for(int i=0;i<4000;i++){clock_ms+=1000;assert(plugin_vm_tick(&vm));}
    assert(blinks==5+3600);
    plugin_vm_close(&vm);
    assert(vm.budget.used==0);
    puts("Sandbox passed");
}
