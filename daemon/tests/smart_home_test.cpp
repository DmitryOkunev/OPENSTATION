#include "system/smart_home.hpp"
#include "assistant/local_commands.hpp"
#include "net/zigbee_control.hpp"
#include <cassert>
#include <cstdio>
#include <ctime>
#include <unistd.h>
using namespace openstation;
using namespace openstation::home;
using V=json::Value;
V parse(const std::string& line) {
    V v;
    assert(json::Parser::parse(line,v));
    return v;
}
int main(){
    {
        std::string cmd="COLOR";
        int value=-1;
        assert(zigbee::control_value(parse(R"({"rgb":"#00FfaA"})"),cmd,value) && cmd=="color" && value==0xffaa);
        assert(zigbee::control_value(parse(R"({"value":"#000000"})"),cmd,value) && value==0);
        assert(zigbee::control_value(parse(R"({"value":16777215})"),cmd,value) && value==0xffffff);
        for (auto s : {"{}",R"({"rgb":"#FFF"})",R"({"rgb":"red"})",R"({"rgb":false})",R"({"value":-1})",
                       R"({"value":16777216})",R"({"value":0.1})",R"({"value":0,"rgb":"#0000FF"})"})
            assert(!zigbee::control_value(parse(s),cmd,value));
        cmd="color_temp";
        assert(!zigbee::control_value(parse("{}"),cmd,value));
        assert(zigbee::control_value(parse(R"({"value":250})"),cmd,value) && value==250);
        cmd="target_temp";
        assert(zigbee::control_value(parse(R"({"value":22.5})"),cmd,value) && value==225);
    }
    const int64_t now=time(nullptr);
    const string key="zb:0x0011223344556677/temperature";
    auto rule=parse(R"({"id":"hot","name":"Жарко","enabled":true,"trigger":"above","source":"zb:0x0011223344556677/temperature","threshold":25,"actions":[{"op":"matrix","text":"Тепло"},{"op":"off","target":"zb:0x0011223344556677"}]})");
    assert(valid_rule(rule));
    auto bad=rule;
    bad["actions"].arr_val[0]=parse(R"({"op":"color","target":"zb:0x0011223344556677","value":16711680})");
    assert(valid_rule(bad));
    for (auto invalid : {"-1","1.5","16777216","null","true","\"red\""}) {
        bad["actions"].arr_val[0]["value"]=parse(invalid);
        assert(!valid_rule(bad));
    }
    bad["actions"].arr_val[0]=parse(R"({"op":"color","target":"ha:light.living","value":255})");
    assert(!valid_rule(bad));
    bad["actions"].arr_val[0]=parse(R"({"op":"volume","value":101})");
    assert(!valid_rule(bad));
    bad["actions"].arr_val[0]=parse(R"({"op":"off","target":"ha:light.all"})");
    assert(!valid_rule(bad));
    bad["actions"].arr_val[0]=parse(R"({"op":"off","target":"ha:light.living"})");
    assert(valid_rule(bad));
    bad["actions"].arr_val[0]=parse(R"({"op":"on","target":"ha:lock.front"})");
    assert(!valid_rule(bad));
    auto req=parse(R"({"op":"save","rev":0})");
    req["rule"]=rule;
    const auto status=parse(R"({"op":"status"})");
    char path[]="home-test-XXXXXX";
    assert(mkdtemp(path));
    const string dir=path;
    Job j;
    {
        Engine e(dir);
        assert(e.request(req,now).status==200);
        assert(e.request(req,now).status==409);
        auto sample=[&](int seconds,double value){
            e.ingest({key,"Датчик",value,now+seconds});
        };
        sample(-1500,30);
        assert(!e.next(j,now-1500));
        sample(-1200,24);
        sample(-1100,26);
        assert(e.next(j,now-1100)&&j.id=="hot"&&j.steps.arr_val.size()==2);
        sample(-1099,27);
        sample(-1098,24);
        sample(-1097,26);
        assert(!e.next(j,now-1096));
        sample(-900,20);sample(-800,27);
        assert(e.next(j,now-800));
        sample(-600,24);sample(-500,23);
        sample(-100,22);
        sample(-90,-327.68);
        string line;
        assert(e.reading(key,now,line)&&line=="22.0 C");
        assert(!e.reading(key,now+4000,line));
        auto h=parse(R"({"op":"history"})");
        h["key"]=V::make_str(key);
        assert(e.request(h,now).body["points"].arr_val.size()>=3);
        e.flush(now,true);
        rule["trigger"]=V::make_str("manual");
        rule["name"]=V::make_str("Я дома");
        req["rule"]=rule;req["rev"]=V::make_int(1);
        assert(e.request(req,now).status==200);
        assert(local_voice::parse("алиса, я дома","алиса").kind==local_voice::Kind::Scene);
        assert(local_voice::parse("алиса, спокойной ночи","алиса").kind==local_voice::Kind::Scene);
        assert(local_voice::parse("алиса, доброй ночи!","алиса").text=="спокойной ночи");
        assert(local_voice::parse("выполни сценарий спокойной ночи","алиса").text=="спокойной ночи");
        assert(local_voice::parse("активируй сценарий вечер","алиса").text=="вечер");
        assert(local_voice::parse("запусти сценарий кино").text=="кино");
        assert(local_voice::scene_candidate_phrase("алиса, кино пожалуйста","алиса")=="кино");
        assert(e.voice("я дома",now)=="Запускаю сценарий");
        assert(e.voice("Алиса, выполни сценарий «Я дома»!",now+5).empty()); //wake prefix stripped by caller; prefix+quotes stripped here:
        assert(e.voice("выполни сценарий «Я дома»!",now+5)=="Запускаю сценарий");
        assert(e.manual_scenarios_json().arr_val.size()==1);
        assert(e.get_assistant_summary().find("Я дома")!=string::npos);
        assert(e.next(j,now));
        assert(e.voice("я дом",now).empty());
    }
    {
        Engine e(dir);
        string line;
        assert(e.reading(key,now,line)&&line=="22.0 C");
        assert(e.request(status,now).body["rules"].arr_val.size()==1);
        auto toggle=parse(R"({"op":"toggle","id":"hot","rev":2})");
        assert(e.request(toggle,now).status==200);
        e.voice("Я дома",now);
        assert(!e.next(j,now));
        auto when=static_cast<time_t>(now);
        tm local{};
        localtime_r(&when,&local);
        char clock[6];strftime(clock,sizeof(clock),"%H:%M",&local);
        rule["trigger"]=V::make_str("time");
        rule["time"]=V::make_str("25:10");rule["days"]=V::make_int(127);
        assert(!valid_rule(rule));
        rule["time"]=V::make_str(clock);
        req["rule"]=rule;req["rev"]=V::make_int(3);
        assert(e.request(req,now).status==200);
        e.tick(now-60);e.tick(now);e.tick(now);
        assert(e.next(j,now)&&!e.next(j,now));
        const auto ha=parse(R"([{"entity_id":"sensor.xiaomi_temp","device_class":"temperature","state":"77","unit":"°F","name":"Xiaomi"},
            {"entity_id":"sensor.meter","device_class":"energy","state":"1234","unit":"Wh"},
            {"entity_id":"sensor.aqara","device_class":"power","state":"1.2","unit":"kW"},
            {"entity_id":"sensor.bad","device_class":"power","state":"unknown","unit":"W"},
            {"entity_id":"binary_sensor.window","device_class":"window","state":"on"}])");
        auto m=from_ha(ha,now);
        assert(m.size()==4&&m[0].value==25&&m[1].value==1.234&&m[2].value==1200&&m[3].value==1);
        assert(e.request(parse(R"({"op":"ha","enabled":true,"rev":4})"),now).status==200);
        e.ha_result(ha,true,now);
        assert(e.reading(m[0].key,now,line));
        e.ha_result(V{},false,now);
        assert(!e.reading(m[0].key,now,line));
        assert(e.request(parse(R"({"op":"delete","id":"hot","rev":5})"),now).status==200);
        assert(e.request(status,now).body["rules"].arr_val.empty());
        e.ingest({key,"Датчик",24,now});
        rule["trigger"]=V::make_str("above");
        req["rule"]=rule;req["rev"]=V::make_int(6);
        assert(e.request(req,now).status==200);
        e.ingest({key,"Датчик",26,now+1});
        assert(e.next(j,now+1));
        string contact="zb:0x0011223344556677/open";
        rule["trigger"]=V::make_str("rise");rule["source"]=V::make_str(contact);
        req["rule"]=rule;req["rev"]=V::make_int(7);
        assert(e.request(req,now).status==200);
        e.ingest({contact,"Дверь",0,now});
        e.ingest({contact,"Дверь",1,now+7200});
        assert(e.next(j,now+7200)&&!e.next(j,now+7200));
        e.reset_rules(now+7300);
        assert(e.request(status,now+7300).body["rules"].arr_val.empty());
    }
    unlink((dir+"/home_rules.json").c_str());
    unlink((dir+"/home_history.json").c_str());
    assert(rmdir(path)==0);
    puts("HOME_ENGINE_OK");
}
