// Included inside tabani's private namespace, after the shared state.
class Operations final : public WorldScript {
    Time minuteSeen=-1;
public:
    Operations():WorldScript("AntiTabaniOps",{WORLDHOOK_ON_UPDATE}) {}
    void OnUpdate(uint32) override {
        Time now=std::time(nullptr);
        if (minuteSeen==now/60) return;
        minuteSeen=now/60;
        std::vector<std::string> messages;
        {
            std::lock_guard lock(gate);
            if (!announce) return;
            for (unsigned i=2;i<labels.size();++i) {
                auto open=[&](Time t){return effective(i,t).open(localMinute(t,offset));};
                std::string prefix=std::string("[AntiTabani] ")+labels[i];
                if (open(now)!=open(now-60)) messages.push_back(prefix+(open(now)?" opened.":" closed."));
                if (!open(now)) continue;
                for(int n=1;n<=30;++n) if(!open(now+n*60)) {
                    if(n==5 || n==10 || n==30) messages.push_back(prefix+" closes in "+std::to_string(n)+" min.");
                    break;
                }
            }
        }
        if(messages.empty()) return;
        for(auto const& entry:sWorldSessionMgr->GetAllSessions()) {
            auto* session=entry.second;
            if(!session || !session->GetPlayer()) continue;
            for(auto const& msg:messages) ChatHandler(session).SendSysMessage(msg.c_str());
        }
    }
};
class MatchAudit final : public AllBattlegroundScript {
public:
    MatchAudit():AllBattlegroundScript("AntiTabaniMatch",{ALLBATTLEGROUNDHOOK_ON_BATTLEGROUND_END}) {}
    void OnBattlegroundEnd(Battleground* bg,TeamId win) override {
        if(!bg || !bg->isArena() || !bg->isRated() || (win!=TEAM_ALLIANCE && win!=TEAM_HORDE)) return;
        bool sql;
        { std::lock_guard lock(gate); if(!enabled) return; sql=persist; }
        TeamId lose=win==TEAM_ALLIANCE ? TEAM_HORDE : TEAM_ALLIANCE;
        Id w=bg->GetArenaTeamIdForTeam(win), l=bg->GetArenaTeamIdForTeam(lose);
        if(!w || !l || w==l) return;
        auto rating=[](Id id)->Id { auto* t=sArenaTeamMgr->GetArenaTeamById(id); return t?t->GetRating():0; };
        {
            std::lock_guard lock(gate);
            // The final PvP kill may arrive AFTER the match-end callback.
            if (sanctions.rating && finished.size()<4096)
                finished.try_emplace(bg->GetInstanceID(),Finish{w,l,tick()+60,false});
        }
        Id wr=rating(w), lr=rating(l);
        std::uint64_t dmg=0,heal=0;
        for(auto const& entry:*bg->GetPlayerScores()) if(entry.second) {
            dmg+=entry.second->GetDamageDone(); heal+=entry.second->GetHealingDone();
        }
        LOG_INFO("server","AntiTabani rated match={} winner={} loser={} ratingW={} ratingL={} damage={} healing={} elapsedMs={}",bg->GetInstanceID(),w,l,wr,lr,dmg,heal,bg->GetStartTime());
        if(sql) CharacterDatabase.Execute("INSERT INTO antitabani_matches(instance_id,bracket,winner,loser,rating_w,rating_l,damage,healing,elapsed_ms) VALUES ({},{},{},{},{},{},{},{},{})",bg->GetInstanceID(),int(bg->GetArenaType()),w,l,wr,lr,dmg,heal,bg->GetStartTime());
    }
};
class Admin final : public CommandScript {
    static bool authorized(ChatHandler* h) {return h && h->GetSession() && h->GetSession()->GetSecurity()>=SEC_ADMINISTRATOR;}
    static bool status(ChatHandler* h) {
        if(!authorized(h)) return false;
        std::lock_guard lock(gate);
        h->PSendSysMessage("AntiTabani enabled={} mode={} pairs={} pending={} SQL={}",enabled,engine.p.mode,engine.history.size(),jobs.size(),persist);
        Time now=std::time(nullptr);
        for (unsigned i=2;i<labels.size();++i) h->PSendSysMessage("{}: {}",labels[i],effective(i,now).open(localMinute(now,offset))?"open":"closed");
        return true;
    }
    static bool control(ChatHandler* h,std::string group,std::string action) {
        if(!authorized(h) || (group!="arena" && group!="bg")) return false;
        if(action!="open" && action!="close" && action!="auto") return false;
        { std::lock_guard lock(gate); forced[group=="arena"]=action=="auto"?-1:int(action=="open"); }
        LOG_INFO("server","AntiTabani admin={} group={} action={}",h->GetSession()->GetAccountId(),group,action);
        return status(h);
    }
    static bool history(ChatHandler* h,uint32 account) {
        if(!authorized(h)) return false;
        std::lock_guard lock(gate);
        int left=25;
        for(auto const& [k,v]:engine.history) if(!account || std::get<0>(k)==account) {
            int active=int(std::count_if(v.begin(),v.end(),[](Time t){return tick()-t<engine.p.strikesTTL;}));
            if(!active) continue;
            h->PSendSysMessage("account={} target={} zone={} active={}",std::get<0>(k),std::get<1>(k),int(std::get<2>(k)),active);
            if(!--left) break;
        }
        h->PSendSysMessage("Shown {} (max 25)",25-left); return true;
    }
    static bool reset(ChatHandler* h,uint32 account) {
        if(!authorized(h) || !account) return false;
        std::lock_guard lock(gate);
        auto ours=[&](auto const& v){return std::get<0>(v.first)==account;};
        std::erase_if(engine.history,ours); std::erase_if(engine.runs,ours);
        std::erase_if(claims,[&](auto const& c){return c.second.account==account;});
        std::erase_if(jobs,[&](Job const& j){return j.account==account;});
        LOG_INFO("server","AntiTabani admin={} reset={}",h->GetSession()->GetAccountId(),account);
        h->PSendSysMessage("Reset active evidence for {}. Existing bans unchanged.",account); return true;
    }
    static bool deduct(ChatHandler* h,uint32 account,uint32 honor,uint32 arena,std::string confirm) {
        if(!authorized(h) || confirm!="CONFIRM" || (!honor && !arena)) return false;
        auto* p=h->getSelectedPlayer();
        if(!p || !p->GetSession() || p->GetSession()->GetAccountId()!=account || p->GetSession()->GetSecurity()!=SEC_PLAYER || honor>p->GetHonorPoints() || arena>p->GetArenaPoints() || honor>75000 || arena>5000) return false;
        LOG_INFO("server","AntiTabani admin={} manual deduction account={} guid={} honor={} arena={}",h->GetSession()->GetAccountId(),account,p->GetGUID().GetCounter(),honor,arena);
        if(honor) p->ModifyHonorPoints(-int32(honor));
        if(arena) p->ModifyArenaPoints(-int32(arena));
        h->PSendSysMessage("Account {}: deducted {} honor and {} arena points.",account,honor,arena); return true;
    }
public:
    Admin():CommandScript("AntiTabaniAdmin") {}
    Acore::ChatCommands::ChatCommandTable GetCommands() const override {
        using namespace Acore::ChatCommands;
        static ChatCommandTable sub={
            {"status",status,rbac::RBAC_PERM_COMMAND_SERVER_INFO,Console::No},
            {"queue",control,rbac::RBAC_PERM_COMMAND_SERVER_INFO,Console::No},
            {"history",history,rbac::RBAC_PERM_COMMAND_SERVER_INFO,Console::No},
            {"reset",reset,rbac::RBAC_PERM_COMMAND_SERVER_INFO,Console::No},
            {"deduct",deduct,rbac::RBAC_PERM_COMMAND_SERVER_INFO,Console::No}};
        static ChatCommandTable root={{"tabani",sub}}; return root;
    }
};
