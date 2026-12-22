#define PCM4_STAGE6_DB 1
#define main stage5_fixture_main
#include "../../../tests/test_pcm4_hook.c"
#undef main

static void snapshot(const char *prefix,const char *slot,unsigned seq,unsigned p)
{
    char path[512];FILE *f;snprintf(path,sizeof(path),"%ssettings-%s",prefix,slot);
    f=fopen(path,"w");assert(f);assert(fprintf(f,"PCM4DB1\n%u\n%u\n%u\nEND1\n",seq,p,seq^p^1234567u)>0);assert(!fclose(f));
}
static void safe_config(const char *path,const char *text)
{FILE *f=fopen(path,"w");assert(f);assert(fputs(text,f)>=0);assert(!fclose(f));}
static void expect_geometry(CF response,unsigned x,unsigned y,unsigned w,unsigned h)
{
    CF display=cf.at(get(response,"displays"),1),view=cf.at(get(display,"viewAreas"),0),safe=get(view,"safeArea");
    assert(integer(safe,"originXPixels",NULL)==x && integer(safe,"originYPixels",NULL)==y);
    assert(integer(safe,"widthPixels",NULL)==w && integer(safe,"heightPixels",NULL)==h);
    assert(integer(display,"widthPixels",NULL)==448 && integer(display,"heightPixels",NULL)==448);
    assert(integer(display,"widthPhysical",NULL)==110 && integer(display,"heightPhysical",NULL)==110);
}
int main(void)
{
    char root[]="/tmp/pcm4-stage6-XXXXXX",prefix[512],path[600];unsigned p,got,cases=0;
    Mutable result;CF session,other,response;Status error=0;Boolean done=0;
    assert(mkdtemp(root));snprintf(prefix,sizeof(prefix),"%s/db-",root);assert(!setenv("PCM4_TEST_DB_PREFIX",prefix,1));
    assert(!pcm4_db_profile(&got));
    for(p=0;p<512;p++) {
        snapshot(prefix,"a",1,p);
        if((p&3u)!=3 && (p&12u)!=12 && (p&48u)!=48){assert(pcm4_db_profile(&got) && got==p);cases++;}
        else assert(!pcm4_db_profile(&got));
    }
    assert(cases==216);
    /* Parser rejects partial, oversized, signed and out-of-aperture inputs. */
    {struct pcm4_safe_geometry g;const char *bad[]={"", "PCM4SAFE1\n104 44 240 360\n", "PCM4SAFE1\n-1 44 240 360\nEND1\n",
      "PCM4SAFE1\n0 0 448 448\nEND1\n", "PCM4SAFE1\n104 44 0 360\nEND1\n", "PCM4SAFE1\n9999999999 44 240 360\nEND1\n",
      "PCM4SAFE1\n104 44 240 360\nEND1\nextra", "PCM4SAFE1\n104 44 400 360\nEND1\n"};unsigned i;
     assert(pcm4_safe_parse("PCM4SAFE1\n104 44 240 360\nEND1\n",&g));assert(g.x==104&&g.y==44&&g.w==240&&g.h==360);
     for(i=0;i<sizeof(bad)/sizeof(bad[0]);i++)assert(!pcm4_safe_parse(bad[i],&g));}
    snapshot(prefix,"a",9,256);snapshot(prefix,"b",10,261);assert(pcm4_db_profile(&got)&&got==261);
    snprintf(path,sizeof(path),"%ssettings-b",prefix);{FILE *f=fopen(path,"w");assert(f);fputs("PCM4DB1\n11\n",f);fclose(f);}
    assert(pcm4_db_profile(&got)&&got==256);
    snapshot(prefix,"b",9,257);assert(!pcm4_db_profile(&got));
    snapshot(prefix,"b",10,3);assert(pcm4_db_profile(&got)&&got==256);
    {const char *bad[]={"PCM4DB1\n2147483648\n0\n0\nEND1\n","PCM4DB1\n1\n256\n0\nEND1\n","PCM4DB1\n1\n256\n1234822\nEND1\nextra","PCM4DB1\n0\n0\n1234567\nEND1\n"};unsigned i;
     snprintf(path,sizeof(path),"%ssettings-a",prefix);assert(!unlink(path));
     snprintf(path,sizeof(path),"%ssettings-b",prefix);
     for(i=0;i<sizeof(bad)/sizeof(bad[0]);i++){FILE *f=fopen(path,"w");assert(f);fputs(bad[i],f);fclose(f);assert(!pcm4_db_profile(&got));}}
    cf.string=text_new;cf.data=data_new;knob_descriptor=knob_new;cf.type=kind;cf.equal=cf_equal;cf.boolean_false=make(5);cf.dict_type=dictionary_kind;cf.array_type=array_kind;
    cf.dict_count=count;cf.array_count=count;cf.keys=all_keys;cf.get=lookup;cf.at=element;
    cf.retain=retained;cf.release=released;cf.set=set_value;cf.remove=remove_value;
    cf.append=append_value;cf.integer=get_integer;cf.set_integer=set_integer;cf.dictionary=new_dictionary;cf.array=new_array;
    stock_info=info_stock;stock_setup=setup_stock;stock_teardown=teardown_stock;
    result=dict();{Mutable displays=array(),display=dict();cf.append(displays,display);assert(!put(result,"displays",displays));cf.release(displays);cf.release(display);}
    stock_response=result;session=dict();other=dict();enabled=1;
    /* Missing DB snapshot delegates both advertisement paths unchanged. */
    response=info_hook((void *)session,NULL,NULL,&error);assert(response==result);cf.release(response);
    {CF req=dict();assert(!actual_setup_hook((void *)session,req,&response));assert(response==result);cf.release(response);cf.release(req);}
    /* Enabling while connected cannot half-enable an already negotiated session. */
    snapshot(prefix,"a",12,256|1|4|32);
    response=info_hook((void *)session,NULL,NULL,&error);assert(response==result);cf.release(response);
    teardown_hook((void *)session,NULL,0,&done);
    response=info_hook((void *)session,NULL,NULL,&error);assert(response!=result && count(get(response,"displays"))==2);cf.release(response);
    {CF req=dict();assert(!actual_setup_hook((void *)session,req,&response));assert(response!=result && count(get(response,"enabledFeatures"))==2);cf.release(response);cf.release(req);}
    assert(configured_layout()==(1|4|32));
    snapshot(prefix,"b",13,1|4|32);
    response=info_hook((void *)session,NULL,NULL,&error);assert(response!=result);cf.release(response);
    /* New connection reads disabled, with stock advertisement preserved. */
    response=info_hook((void *)other,NULL,NULL,&error);assert(response==result);cf.release(response);
    {CF req=dict();assert(!actual_setup_hook((void *)other,req,&response));assert(response==result);cf.release(response);cf.release(req);}
    teardown_hook((void *)other,NULL,0,&done);assert(!db_session);
    /* Geometry is latched per retained session and reloaded after full teardown. */
    snapshot(prefix,"a",14,256);
    snprintf(path,sizeof(path),"%s/safe.conf",root);assert(!setenv("PCM4_TEST_SAFE_CONFIG",path,1));
    {struct pcm4_safe_geometry g=pcm4_safe_load();assert(g.source==0 && g.w==240);}
    safe_config(path,"PCM4SAFE1\n104 44 240 360\nEND1\n");
    response=info_hook((void *)session,NULL,NULL,&error);expect_geometry(response,104,44,240,360);cf.release(response);
    safe_config(path,"PCM4SAFE1\n74 74 300 300\nEND1\n");
    response=info_hook((void *)session,NULL,NULL,&error);expect_geometry(response,104,44,240,360);cf.release(response);
    teardown_hook((void *)session,NULL,0,&done);
    response=info_hook((void *)session,NULL,NULL,&error);expect_geometry(response,74,74,300,300);cf.release(response);
    teardown_hook((void *)session,NULL,0,&done);
    safe_config(path,"PCM4SAFE1\n0 0 448 448\nEND1\n");
    {struct pcm4_safe_geometry g=pcm4_safe_load();assert(g.source==2 && g.w==240);}
    response=info_hook((void *)session,NULL,NULL,&error);expect_geometry(response,104,44,240,360);cf.release(response);
    teardown_hook((void *)session,NULL,0,&done);
    assert(!unlink(path));assert(!mkfifo(path,0600));
    {struct pcm4_safe_geometry g=pcm4_safe_load();assert(g.source==2 && g.w==240);}
    assert(!unlink(path));assert(!unsetenv("PCM4_TEST_SAFE_CONFIG"));
    /* The input experiment is latched at /info like the display geometry. */
    { /* No stock HID list: advertisement must still work and latch. */
     assert(!setenv("PCM4_TEST_CLUSTER_CONFIG",root,1));save_setting(root,"cluster-knob","on\n");
     response=info_hook((void *)session,NULL,NULL,&error);
     assert(integer(cf.at(get(response,"displays"),1),"features",NULL)==2);cf.release(response);
     save_setting(root,"cluster-knob","off\n");
     response=info_hook((void *)session,NULL,NULL,&error);
     assert(integer(cf.at(get(response,"displays"),1),"features",NULL)==2);cf.release(response);
     teardown_hook((void *)session,NULL,0,&done);
     response=info_hook((void *)session,NULL,NULL,&error);
     assert(integer(cf.at(get(response,"displays"),1),"features",NULL)==0);cf.release(response);
     teardown_hook((void *)session,NULL,0,&done);
     snprintf(path,sizeof(path),"%s/cluster-knob",root);assert(!unlink(path));assert(!unsetenv("PCM4_TEST_CLUSTER_CONFIG"));}
    cf.release(session);cf.release(other);cf.release(result);cf.release(cf.boolean_false);assert(!live);
    snprintf(path,sizeof(path),"%ssettings-a",prefix);assert(!unlink(path));snprintf(path,sizeof(path),"%ssettings-b",prefix);assert(!unlink(path));assert(!rmdir(root));
    puts("PASS: Stage6 all 216 profiles, torn/corrupt/missing snapshots, sequence selection, stock delegation, both advertisement gates, reconnect-only enable and retained session cleanup");
    return 0;
}
