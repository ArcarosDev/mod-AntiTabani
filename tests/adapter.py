# Adapter smoke test with local substitutes, NOT an AzerothCore build.
import pathlib, subprocess, tempfile, os, shlex, re
root=pathlib.Path(__file__).resolve().parents[1]
source=root/'src/AntiTabani.cpp'
with tempfile.TemporaryDirectory(dir='.') as d:
    path=pathlib.Path(d).resolve()
    for header in re.findall(r'#include "(.*?)"',source.read_text()):
        if header!='Tabani.h': (path/header).touch()
    (path/'ops.h').write_text((root/'tests/ops.h.in').read_text())
    test=path/'smoke.cpp'
    test.write_text(r'''
#include <cassert>
#include <string>
#include <vector>
#include <map>
#include <iostream>
using uint32=unsigned;using uint8=unsigned char;using int32=int;using ObjectGuid=int;using BattlegroundTypeId=int;using GroupJoinBattlegroundResult=int;
enum {SEC_PLAYER=0,ERR_GROUP_JOIN_BATTLEGROUND_FAIL=0,BAN_SUCCESS=0,WORLDHOOK_ON_UPDATE,WORLDHOOK_ON_AFTER_CONFIG_LOAD,UNITHOOK_ON_DAMAGE,PLAYERHOOK_ON_PVP_KILL,PLAYERHOOK_CAN_JOIN_IN_ARENA_QUEUE,PLAYERHOOK_CAN_JOIN_IN_BATTLEGROUND_QUEUE};
#define LOG_ERROR(...) ((void)0)
#define LOG_INFO(...) ((void)0)
int warned=0,kicked=0,banned=0;
struct Player;
struct Battleground;
struct WorldSession {Player* player=nullptr; Player* GetPlayer(){return player;} WorldSession(unsigned i):id(i){} unsigned id; int sec=0; std::string address="127.0.0.1"; bool closed=false; bool IsSocketClosed(){return closed;} std::string const& GetRemoteAddress(){return address;} auto GetAccountId(){return id;} int GetSecurity(){return sec;} void KickPlayer(std::string){++kicked;}} x{1},y{2};
struct Player;
struct Unit {bool IsPlayer(){return true;} Player* ToPlayer();};
struct Player:Unit {WorldSession* s; Player(WorldSession* v):s(v){} WorldSession* GetSession(){return s;} int area=0,honor=10,points=5; Battleground* bg=nullptr; Battleground* GetBattleground(){return bg;} void LeaveBattleground(Battleground*){area=0;} bool IsInWorld(){return true;} unsigned GetArenaTeamId(int){return 1;} Player GetGUID(){return *this;} unsigned GetCounter(){return 123;} bool InArena(){return area==2;}bool InBattleground(){return area!=0;} unsigned GetInstanceId(){return 999;} unsigned GetMapId(){return 1;} unsigned GetHonorPoints(){return honor;} unsigned GetArenaPoints(){return points;} void ModifyHonorPoints(int n){honor+=n;} void ModifyArenaPoints(int n){points+=n;}};
Player* Unit::ToPlayer(){return static_cast<Player*>(this);}
struct WorldScript {WorldScript(const char*,std::vector<int>){}virtual void OnAfterConfigLoad(bool){}virtual void OnUpdate(unsigned)=0;};
struct UnitScript {UnitScript(const char*,bool,std::vector<int>){}virtual void OnDamage(Unit*,Unit*,unsigned&)=0;};
struct PlayerScript {PlayerScript(const char*,std::vector<int>){}virtual void OnPlayerPVPKill(Player*,Player*)=0;virtual bool OnPlayerCanJoinInBattlegroundQueue(Player*,int,int,uint8,int&)=0;virtual bool OnPlayerCanJoinInArenaQueue(Player*,int,uint8,int,uint8,uint8,int&)=0;};
struct ChatHandler {WorldSession* s; ChatHandler(WorldSession* v):s(v){} WorldSession* GetSession(){return s;} Player* getSelectedPlayer(){return nullptr;} void SendSysMessage(const char*){}template<class... T> void PSendSysMessage(T...){++warned;}};
struct Config {template<class T>T GetOption(std::string,T v){return v;}} cfg,*sConfigMgr=&cfg;
struct Sessions {std::map<unsigned,WorldSession*> GetAllSessions(){return {};} WorldSession* FindSession(unsigned){return &x;}} mgr,*sWorldSessionMgr=&mgr;
struct AccountMgr {static bool GetName(unsigned,std::string& n){n="test";return true;}static unsigned GetId(std::string){return 1;}};
unsigned TimeStringToSecs(std::string d){return d=="24h"?86400:0;}
struct BanMgr {int BanAccount(std::string,std::string d,std::string,std::string){assert(d=="24h");++banned;return 0;}} bm,*sBan=&bm;
#include "ops.h"
#include "AntiTabani.cpp"
int main(){
 using namespace tabani;
 Controller c; Players p; Combat u; Player a(&x),b(&y); int err=4;
 c.OnAfterConfigLoad(false);
 assert(p.OnPlayerCanJoinInArenaQueue(&a,0,0,0,0,0,err));
 for(int i=0;i<2;i++){
   int now=localMinute(std::time(nullptr),offset);
   queues[i]={1,(now+1439)%1440,(now+2)%1440};
 }
 assert(!p.OnPlayerCanJoinInArenaQueue(&a,0,0,0,0,0,err)&&!err);
 assert(!p.OnPlayerCanJoinInBattlegroundQueue(&a,0,0,0,err));
 assert(warned==2);
 for(int open=0;open<3;open++) {
   queues[2+open]=Schedule{};
   for(int slot=0;slot<3;slot++)
     assert(p.OnPlayerCanJoinInArenaQueue(&a,0,slot,0,1,1,err)==(slot==open));
   queues[2+open]={-1,0,0};
 }
 queues[5]=Schedule{};
 assert(p.OnPlayerCanJoinInArenaQueue(&a,0,1,0,0,0,err));
 assert(!p.OnPlayerCanJoinInArenaQueue(&a,0,1,0,1,1,err));
 auto utc=std::time(nullptr);
 assert(!p.OnPlayerCanJoinInBattlegroundQueue(&a,0,2,0,err));
 weekly[weekday(utc,offset)][7]=Schedule{};
 assert(p.OnPlayerCanJoinInBattlegroundQueue(&a,0,2,0,err));
 forced[0]=0; assert(!p.OnPlayerCanJoinInBattlegroundQueue(&a,0,2,0,err)); forced[0]=-1;
 MatchAudit audit; Battleground bg;
 audit.OnBattlegroundEnd(&bg,TEAM_ALLIANCE); assert(!CharacterDatabase.writes);
 persist=true; audit.OnBattlegroundEnd(&bg,TEAM_NEUTRAL); assert(!CharacterDatabase.writes);
 audit.OnBattlegroundEnd(&bg,TEAM_HORDE); assert(CharacterDatabase.writes==1);
 warned=0;
 uint32 dmg=42; u.OnDamage(&b,&a,dmg); p.OnPlayerPVPKill(&a,&b); assert(engine.runs.empty()&&dmg==42);
 c.OnAfterConfigLoad(true); assert(engine.p.mode==0); engine.p.mode=1; engine.runs[{1,2,WorldPvP,0}]={tick()-60,tick()-10,5,{}};
 p.OnPlayerPVPKill(&a,&b); c.OnUpdate(1); assert(warned==1);
 jobs.push_back({1,{Kick},tick()}); c.OnUpdate(1); assert(kicked==1);
 jobs.push_back({1,{Ban},tick()}); c.OnUpdate(1); assert(banned==1);
 x.sec=1; jobs.push_back({1,{Ban},tick()}); c.OnUpdate(1); assert(banned==1);
 x.sec=0; jobs.push_back({1,{Ban},tick()-15}); c.OnUpdate(1); assert(banned==1);
 x.address="headless"; jobs.push_back({1,{Ban},tick()}); c.OnUpdate(1); assert(banned==1);
 c.OnAfterConfigLoad(true); p.OnPlayerPVPKill(&a,&b); assert(engine.runs.empty());
 x.address="127.0.0.1"; y.address="headless"; p.OnPlayerPVPKill(&a,&b); assert(engine.runs.empty());
 x.closed=true; jobs.push_back({1,{Kick},tick()}); c.OnUpdate(1); assert(kicked==1);
 x.closed=false; x.player=&a; a.bg=&bg; a.area=1; bg.arena=false;
 Sanctions rules{2,100,3,12,true};
 Job penalty{1,{Kick,9,2},tick(),BG,999,0,124};
 applyPlayerPenalty(&x,penalty,rules); assert(a.honor==10 && a.area==1);
 penalty.character=123; applyPlayerPenalty(&x,penalty,rules); assert(a.honor==0 && !a.area);
 a.area=2; bg.arena=true; penalty.area=Arena; penalty.team=1;
 applyPlayerPenalty(&x,penalty,rules); assert(a.points==2);
 sanctions=rules; audit.OnBattlegroundEnd(&bg,TEAM_ALLIANCE); settleRatings(tick());
 claims[{999,1}]={1,1,tick()+60}; settleRatings(tick()); assert(teams.GetRating()==988);
 claims[{999,1}]={1,1,tick()+60}; audit.OnBattlegroundEnd(&bg,TEAM_ALLIANCE); settleRatings(tick()); assert(teams.GetRating()==988);
 finished.clear(); claims[{999,1}]={1,1,tick()+60}; audit.OnBattlegroundEnd(&bg,TEAM_HORDE); settleRatings(tick()); assert(teams.GetRating()==988 && claims.empty());
 offset=0; queues[0]={1,1320,600}; Time start=86400*10+23*3600;
 assert(nextOpening(0,start)==start+11*3600);
 weekly[weekday(start+86400,0)][0]={2,720,900}; assert(nextOpening(0,start)==start+13*3600);
 forced[0]=0; assert(!nextOpening(0,start));
 std::cout<<"PASS: simulated deductions, identity check, BG exit, winner-only rating, schedule rollover\n";
 std::cout<<"PASS: simulated headless killer/victim, closed socket, weekly BG, bracket overrides and match audit\n";
 std::cout<<"PASS: adapter substitutes, queues, response, warning, kick, ban request, staff and stale job\n";
}
''')
    subprocess.run(shlex.split(os.environ.get('CXX','g++'))+['-std=c++20','-I'+str(path),'-I'+str(source.parent),str(test),'-o',str(path/'run')],check=True)
    subprocess.run([str(path/'run')],check=True)
