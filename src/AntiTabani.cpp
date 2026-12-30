// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Arcaros — AntiTabani for AzerothCore
#include "PlayerScript.h"
#include "UnitScript.h"
#include "WorldScript.h"
#include "Player.h"
#include "WorldSession.h"
#include "WorldSessionMgr.h"
#include "AccountMgr.h"
#include "BanMgr.h"
#include "Util.h"
#include "Chat.h"
#include "Config.h"
#include "Log.h"
#include "Tabani.h"
#include "AllBattlegroundScript.h"
#include "Battleground.h"
#include "BattlegroundScore.h"
#include "ArenaTeam.h"
#include "ArenaTeamMgr.h"
#include "CommandScript.h"
#include "RBAC.h"
#include "DatabaseEnv.h"
#include <chrono>
#include <mutex>
#include <ctime>

namespace tabani {
namespace {
Time tick() {
    using namespace std::chrono;
    return duration_cast<seconds>(steady_clock::now().time_since_epoch()).count();
}
Zone zone(Player* p) {return p->InArena()?Arena:(p->InBattleground()?BG:WorldPvP);}
bool human(WorldSession* s) {
    return s && s->GetSecurity()==SEC_PLAYER && !s->GetRemoteAddress().empty() && s->GetRemoteAddress()!="headless";
}
struct Job { Id account; Result result; Time created; Zone area=WorldPvP; Id match=0, team=0; std::uint64_t character=0; };
std::mutex gate;
Engine engine;
std::deque<Job> jobs;
// BG, generic Arena, rated 2/3/5, skirmish. -1 inherits generic Arena.
int offset=210;
constexpr std::array<char const*,13> labels{"BG","Arena","Rated2v2","Rated3v3","Rated5v5","Skirmish","AV","WSG","AB","EOTS","SOTA","IOC","RandomBG"};
constexpr std::array<char const*,7> days{"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
std::array<Schedule,13> queues;
std::array<std::array<Schedule,13>,7> weekly;
int forced[2]={-1,-1};
bool announce=false, persist=false;
Schedule effective(int i,Time utc) {
    int group=i>=1 && i<=5 ? 1 : 0;
    if (forced[group]!=-1) return {forced[group]?0:1,0,1440};
    auto const& day=weekly[weekday(utc,offset)];
    auto s=day[i].mode==-1 ? queues[i] : day[i];
    if (s.mode==-1) s=day[group].mode==-1 ? queues[group] : day[group];
    return s;
}
bool enabled=false;
Time nextCapacityLog=0;
int option(std::string const& key,int value) {return sConfigMgr->GetOption<int32>("AntiTabani."+key,value);}
Schedule schedule(std::string const& name,bool inherit=false) {
    int mode=option(name+".Mode",inherit?-1:0);
    if (inherit && mode==-1) return {-1,0,0};
    Schedule s{mode,
        minute(sConfigMgr->GetOption<std::string>("AntiTabani."+name+".Start","22:00")),
        minute(sConfigMgr->GetOption<std::string>("AntiTabani."+name+".End","10:00"))};
    if (!s.valid()) LOG_ERROR("server.loading","AntiTabani invalid {} schedule; open",name);
    return s;
}
#include "Enforcement.inc"
#include "Operations.inc"
class Controller final : public WorldScript {
    Time nextPrune=0, nextSettlement=0;
public:
    Controller():WorldScript("AntiTabaniWorld",{WORLDHOOK_ON_AFTER_CONFIG_LOAD,WORLDHOOK_ON_UPDATE}) {}
    void OnAfterConfigLoad(bool) override {
        std::lock_guard<std::mutex> lock(gate);
        engine=Engine{}; jobs.clear(); claims.clear(); finished.clear();
        sanctions={option("PenaltyAt",3),option("HonorLoss",0),option("ArenaPointLoss",0),option("TeamRatingLoss",0),option("RemoveFromBG",0)==1};
        if (!sanctions.valid()) {
            sanctions={};
            LOG_ERROR("server.loading","AntiTabani invalid penalty settings; additional sanctions disabled");
        }
        auto& p=engine.p;
        p.mode=option("Mode",0); p.window=option("WindowSeconds",900);
        p.response=option("ResponseSeconds",45); p.strikesTTL=option("StrikeTTL",86400);
        p.limit={option("WorldKills",6),option("BGKills",9),option("ArenaKills",5)};
        p.kick=option("KickAt",2); p.ban=option("BanAt",4); p.hours=option("BanHours",24);
        enabled=option("Enable",1)==1 && p.valid();
        if (!p.valid()) LOG_ERROR("server.loading","AntiTabani invalid policy; detection disabled");
        offset=option("UTCOffsetMinutes",210);
        forced[0]=forced[1]=-1;
        announce=option("Announce",0)==1;
        persist=option("AuditSQL",0)==1;
        for (unsigned i=0;i<labels.size();++i) {
            queues[i]=schedule(labels[i],i>=2);
            for (unsigned d=0;d<days.size();++d)
                weekly[d][i]=schedule(std::string(labels[i])+"."+days[d],true);
        }
        if (offset < -720 || offset>840) {
            weekly={}; queues.fill(Schedule{}); offset=0;
            LOG_ERROR("server.loading","AntiTabani invalid timezone; queues open");
        }
        LOG_INFO("server.loading","AntiTabani detection={} mode={} bg={} arena={} offset={} min",enabled,p.mode,queues[0].mode,queues[1].mode,offset);
    }
    void OnUpdate(uint32) override {
        Time now=tick(); Job j{}; int hours; Sanctions rules;
        if (now>=nextSettlement) { settleRatings(now); nextSettlement=now+1; }
        {
            std::lock_guard<std::mutex> lock(gate);
            if (now>=nextPrune) {engine.prune(now); nextPrune=now+30;}
            if (jobs.empty()) return;
            j=jobs.front(); jobs.pop_front(); hours=engine.p.hours; rules=sanctions;
        }
        auto* s=sWorldSessionMgr->FindSession(j.account);
        if (!human(s) || s->IsSocketClosed() || s->GetAccountId()!=j.account || now-j.created>10) {
            LOG_INFO("server","AntiTabani stale/offline job skipped account={}",j.account); return;
        }
        if (j.result.action>=Kick && j.result.strikes>=rules.at) applyPlayerPenalty(s,j,rules);
        if (j.result.action==Warn) {
            ChatHandler(s).PSendSysMessage("[AntiTabani] Warning {}: repeated one-sided PvP kills. Do not arrange kills for rewards. Contact a GM if incorrect.",j.result.strikes);
        } else if (j.result.action==Kick) {
            LOG_INFO("server","AntiTabani kick account={}",j.account);
            s->KickPlayer(std::string("AntiTabani: repeated one-sided PvP kills"));
        } else if (j.result.action==Ban) {
            std::string name,duration=std::to_string(hours)+"h";
            if (hours<1 || hours>720 || TimeStringToSecs(duration)!=uint32(hours*3600) ||
                !AccountMgr::GetName(j.account,name) || name.empty() || AccountMgr::GetId(name)!=j.account) {
                LOG_ERROR("server","AntiTabani unsafe ban skipped account={}",j.account); return;
            }
            if (sBan->BanAccount(name,duration,"Repeated one-sided PvP kills","AntiTabani")==BAN_SUCCESS)
                LOG_INFO("server","AntiTabani account={} ban accepted hours={}",j.account,hours);
            else LOG_ERROR("server","AntiTabani ban failed account={}",j.account);
        }
    }
};
class Combat final : public UnitScript {
public:
    Combat():UnitScript("AntiTabaniCombat",true,{UNITHOOK_ON_DAMAGE}) {}
    void OnDamage(Unit* a,Unit* b,uint32& amount) override {
        if (!amount || !a || !b || a==b || !a->IsPlayer() || !b->IsPlayer()) return;
        auto* x=a->ToPlayer(); auto* y=b->ToPlayer();
        if (!human(x->GetSession()) || !human(y->GetSession())) return;
        std::lock_guard<std::mutex> lock(gate);
        if (enabled) engine.damage(x->GetSession()->GetAccountId(),y->GetSession()->GetAccountId(),zone(x),tick());
    }
};
class Players final : public PlayerScript {
    bool allow(Player* p,int index,GroupJoinBattlegroundResult& err) {
        Time utc=std::time(nullptr), opening; int tz;
        {
            std::lock_guard lock(gate); tz=offset;
            if (effective(index,utc).open(localMinute(utc,tz))) return true;
            opening=nextOpening(index,utc);
        }
        err=ERR_GROUP_JOIN_BATTLEGROUND_FAIL;
        ChatHandler chat(p->GetSession());
        if (!opening) chat.PSendSysMessage("[AntiTabani] {} is closed. No scheduled reopening.",labels[index]);
        else {
            int m=localMinute(opening,tz), absOffset=tz<0?-tz:tz;
            Time wait=(opening-utc+59)/60;
            chat.PSendSysMessage("[AntiTabani] {} is closed. Opens {} {:02}:{:02} UTC{}{:02}:{:02} (in {}h {}m, rounded up).",labels[index],days[weekday(opening,tz)],m/60,m%60,tz<0?"-":"+",absOffset/60,absOffset%60,wait/60,wait%60);
        }
        return false;
    }
public:
    Players():PlayerScript("AntiTabaniPlayers",{PLAYERHOOK_ON_PVP_KILL,PLAYERHOOK_CAN_JOIN_IN_ARENA_QUEUE,PLAYERHOOK_CAN_JOIN_IN_BATTLEGROUND_QUEUE}) {}
    bool OnPlayerCanJoinInBattlegroundQueue(Player* p,ObjectGuid,BattlegroundTypeId type,uint8,GroupJoinBattlegroundResult& e) override {return allow(p,bgIndex(int(type)),e);}
    bool OnPlayerCanJoinInArenaQueue(Player* p,ObjectGuid,uint8 slot,BattlegroundTypeId,uint8,uint8 rated,GroupJoinBattlegroundResult& e) override {
        return allow(p,!rated ? 5 : (slot<3 ? 2+slot : 1),e);
    }
    void OnPlayerPVPKill(Player* killer,Player* victim) override {
        if (!killer || !victim || killer==victim) return;
        auto* x=killer->GetSession(); auto* y=victim->GetSession();
        if (!human(x) || !human(y)) return;
        Id a=x->GetAccountId(), b=y->GetAccountId(); Zone z=zone(killer);
        Time now=tick();
        std::lock_guard<std::mutex> lock(gate);
        if (!enabled) return;
        Id team=0, opponent=0;
        if (z==Arena) {
            auto* bg=killer->GetBattleground();
            if (!bg || !bg->isRated()) return;
            int bracket=bg->GetArenaType();
            if (bracket!=2 && bracket!=3 && bracket!=5) return;
            team=killer->GetArenaTeamId(bracket==2?0:bracket==3?1:2);
            Id left=bg->GetArenaTeamIdForTeam(TEAM_ALLIANCE), right=bg->GetArenaTeamIdForTeam(TEAM_HORDE);
            if (!team || (team!=left && team!=right)) return;
            opponent=team==left?right:left;
            if (!opponent || opponent==team) return;
        }
        auto r=engine.kill(a,b,z,now,killer->GetInstanceId(),team,opponent);
        if (r.action==None) return;
        if (r.action==Capacity || jobs.size()>=256) {
            if (now>=nextCapacityLog) {LOG_ERROR("server","AntiTabani capacity reached; action skipped"); nextCapacityLog=now+60;}
            return;
        }
        LOG_INFO("server","AntiTabani suspect={} target={} zone={} map={} match={} kills={} window={} strikes={} planned={}",
            a,b,int(z),killer->GetMapId(),killer->GetInstanceId(),r.kills,engine.p.window,r.strikes,int(r.action));
        if (persist) CharacterDatabase.Execute("INSERT INTO antitabani_history(suspect,target,zone,map_id,instance_id,kills,strikes,planned) VALUES ({},{},{},{},{},{},{},{})",a,b,int(z),killer->GetMapId(),killer->GetInstanceId(),r.kills,r.strikes,int(r.action));
        Id match=killer->GetInstanceId();
        if (r.action!=Review) jobs.push_back({a,r,now,z,match,team,killer->GetGUID().GetCounter()});
        if (team && sanctions.rating && r.action>=Kick && r.strikes>=sanctions.at && claims.size()<256)
            claims.try_emplace({match,team},Claim{a,team,now+3600});
    }
};
}
void registerScripts() { new Controller(); new Combat(); new Players(); new Operations(); new MatchAudit(); new Admin(); }
}
void Addmod_AntiTabaniScripts() { tabani::registerScripts(); }
