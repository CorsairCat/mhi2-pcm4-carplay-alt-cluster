/* Use the upstream fake CoreFoundation implementation. No vehicle libraries,
 * sockets or actual phone session. Exercise both ends of the JP display path. */
#define main upstream_fixture_main
#include "../../tests/test_pcm4_hook.c"
#undef main
#include "pcm4_cluster_display.h"
#include "pcm4_panel.h"
#include "pcm4_safe_area.h"

static int screen;
static int start_panel(void **out,const struct pcm4_nv_open *p) {
    assert(p->use_layer && p->layer==58 && p->output_device==1);
    *out=&screen; return 0;
}
static int configure_panel(void *s,const struct pcm4_nv_config *v) {
    assert(s==&screen && v->width==1200 && v->height==720 && v->fps==30);
    return 0;
}
static int get_panel(void *s,void *p) { assert(s==&screen); memset(p,0,64); return 0; }
static int set_panel(void *s,const void *p) {
    uint32_t words[16]; memcpy(words,p,64);
    assert(s==&screen && words[5]==1200 && words[6]==720);
    assert(words[7]==0 && words[8]==0 && words[9]==800 && words[10]==480);
    return 0;
}
static int no_decode(void *s,const struct pcm4_nv_input *in,int v) { abort(); }
static int stop_panel(void *s) { assert(s==&screen); return 0; }
int main(int argc,char **argv) {
    assert(argc==3);
    const struct airplay_profile *matched=find_airplay_profile(argv[1]);
    assert(matched && !strcmp(matched->sha256,PCM4_CFG_AIRPLAY_HASH));
    assert(!find_airplay_profile(argv[2]));
    assert(!pcm4_identity_file(argv[2],PCM4_CFG_NVSS_HASH));
    struct pcm4_nv_api api={start_panel,configure_panel,get_panel,set_panel,no_decode,stop_panel};
    struct pcm4_display_config config=PCM4_PANEL_CONFIG;
    struct pcm4_display panel={0};
    struct pcm4_cluster_profile c;
    struct pcm4_safe_geometry g=pcm4_safe_default();
    assert(pcm4_safe_valid(&g));
    assert(pcm4_safe_parse("PCM4SAFE1\n15 15 1170 570\nEND1\n",&g));
    assert(!pcm4_safe_parse("PCM4SAFE1\n31 15 1170 570\nEND1\n",&g));
    assert(!pcm4_safe_parse("PCM4SAFE1\n15 151 1170 570\nEND1\n",&g));
    assert(!pcm4_safe_parse("PCM4SAFE1\n15 15 01170 570\nEND1\n",&g));
    assert(!pcm4_cluster_parse("PCM4PROFILE1\ncluster_profile=cayenne\nEND1\n",&c));
    assert(!pcm4_display_open(&panel,&api,&config));
    assert(!pcm4_display_close(&panel));
    config.destination.width=801;
    assert(pcm4_display_open(&panel,&api,&config)<0);

    cf.string=text_new; cf.data=data_new; knob_descriptor=knob_new; cf.type=kind;
    cf.equal=cf_equal; cf.boolean_false=make(5); stock_platform=inbound_stock;
    cf.dict_type=dictionary_kind; cf.array_type=array_kind; cf.dict_count=count; cf.array_count=count;
    cf.keys=all_keys; cf.get=lookup; cf.at=element; cf.retain=retained; cf.release=released;
    cf.set=set_value; cf.remove=remove_value; cf.append=append_value; cf.integer=get_integer;
    cf.set_integer=set_integer; cf.dictionary=new_dictionary; cf.array=new_array; stock_info=info_stock;
    Mutable base=dict(),primary=dict(),displays=array();
    put_text(primary,"uuid","stock"); put_int(primary,"widthPixels",1326); put_int(primary,"heightPixels",480);
    put_int(primary,"primaryInputDevice",1); cf.append(displays,primary); put(base,"displays",displays);
    stock_response=base;
    Status error=0;
    enabled=1;
    assert(zoom_supported(matched->sha256,1) && !zoom_supported(matched->sha256,0));
    void *phone=NULL;
#ifdef PCM4_STAGE6_DB
    phone=(void *)dict();
    assert(!setenv("PCM4_TEST_DB_PREFIX","./test-",1));
    CF untouched=info_hook(phone,NULL,NULL,&error);
    assert(untouched==base); cf.release(untouched);
    FILE *fp=fopen("test-settings-a","w");assert(fp);
    fprintf(fp,"PCM4DB1\n1\n257\n%u\nEND1\n",1u^257u^1234567u);fclose(fp);
    untouched=info_hook(phone,NULL,NULL,&error);
    assert(untouched==base);cf.release(untouched);
    cluster_session_end(phone);
#endif
    CF res=info_hook(phone,NULL,NULL,&error);
    assert(!error && res!=base && count(get(res,"displays"))==2);
    CF main_display=element(get(res,"displays"),0),alt=element(get(res,"displays"),1);
    assert(integer(main_display,"widthPixels",NULL)==1326 && integer(main_display,"heightPixels",NULL)==480);
    assert(get(main_display,"primaryInputDevice") && !get(alt,"primaryInputDevice"));
    assert(integer(alt,"type",NULL)==111 && integer(alt,"maxFPS",NULL)==30);
    assert(integer(alt,"widthPixels",NULL)==1200 && integer(alt,"heightPixels",NULL)==720);
    assert(integer(alt,"widthPhysical",NULL)==90 && integer(alt,"heightPhysical",NULL)==54);
    CF safe=get(element(get(alt,"viewAreas"),0),"safeArea");
    assert(integer(safe,"originXPixels",NULL)==15 && integer(safe,"originYPixels",NULL)==15);
    assert(integer(safe,"widthPixels",NULL)==1170 && integer(safe,"heightPixels",NULL)==570);
#ifdef PCM4_JP_INITIAL_MAP
    assert(!strcmp(((const struct value *)get(alt,"initialURL"))->text,PCM4_JP_MAP_URL));
    paired_mode=1;
    CF wireless=info_hook(phone,NULL,NULL,&error);
    assert(!error && wireless!=base && count(get(wireless,"displays"))==2);
    CF first=element(get(wireless,"displays"),0),second=element(get(wireless,"displays"),1);
    assert(first==main_display && integer(second,"type",NULL)==111);
    assert(integer(second,"type",NULL)==111 && integer(second,"maxFPS",NULL)==30);
    assert(!strcmp(((const struct value *)get(second,"initialURL"))->text,PCM4_JP_MAP_URL));
    cf.release(wireless);paired_mode=0;
    assert(instrument_fps()==30);
    CF suggestion=str("suggestUI");
    assert(platform_hook(NULL,0,suggestion,NULL,NULL,NULL)==-6714);
    cf.release(suggestion);
#ifdef PCM4_STAGE6_DB
    cluster_session_end(phone);
    fp=fopen("test-settings-b","w");assert(fp);
    fprintf(fp,"PCM4DB1\n2\n258\n%u\nEND1\n",2u^258u^1234567u);fclose(fp);
    CF card=info_hook(phone,NULL,NULL,&error);
    assert(card!=base && !strcmp(((const struct value *)get(element(get(card,"displays"),1),"initialURL"))->text,
                             "maps:/car/instrumentcluster/instructioncard"));
    cluster_session_end(phone);cf.release(card);cf.release(phone);
    remove("test-settings-a");remove("test-settings-b");
#endif
#else
    char url[192];
    profile_url(PCM4_CLUSTER_CARD_ONLY,url,sizeof(url));
    assert(!strcmp(url,"maps:/car/instrumentcluster/instructioncard"));
    profile_url(PCM4_CLUSTER_MAP_CARD|PCM4_CLUSTER_ETA_ON,url,sizeof(url));
    assert(!strcmp(url,"maps:/car/instrumentcluster?showETA=yes"));
#endif
    cf.release(res); cf.release(displays); cf.release(primary); cf.release(base); cf.release(cf.boolean_false);
    puts("PASS: JP 971 library identity, primary display retained, alternate scene, safe bounds and NvSS geometry");
}
