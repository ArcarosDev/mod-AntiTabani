// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Arcaros
// Call schedule and pending-match helpers with gate held.
Time nextOpening(int index, Time now) {
    if (forced[index>=1 && index<=5] == 0) return 0;
    Time day = now/60*60 - localMinute(now,offset)*60;
    for (int d=0; d<=7; ++d,day+=86400) {
        Schedule s=effective(index,day);
        int first=d ? 0 : localMinute(now,offset)+1;
        if (first>=1440) continue;
        if (s.open(first)) return day+first*60;
        int boundary=s.mode==1?s.end:s.start;
        if (boundary>first && boundary<1440 && s.open(boundary)) return day+boundary*60;
    }
    return 0;
}
struct Sanctions {
    int at=3, honor=0, points=0, rating=0;
    bool eject=false;
    bool valid() const {
        return at>=2 && at<=20 && honor>=0 && honor<=75000 && points>=0 && points<=5000 && rating>=0 && rating<=100;
    }
};
Sanctions sanctions;
struct Claim { Id account, team; Time expires; };
std::map<std::pair<Id,Id>,Claim> claims; // instance, team

struct Finish { Id winner, loser; Time expires; bool settled; };
std::map<Id,Finish> finished;

// World update: never hold the detector mutex during team or database calls.
void settleRatings(Time now) {
    std::vector<std::tuple<Id,Id,int>> ready;
    {
        std::lock_guard lock(gate);
        std::erase_if(finished,[now](auto const& e){return e.second.expires<=now;});
        std::erase_if(claims,[&](auto const& e){
            if (e.second.expires<=now) return true;
            Id match=e.first.first;
            auto it=finished.find(match);
            if (it==finished.end()) return false;
            auto& result=it->second;
            if (!result.settled && result.winner==e.second.team) {
                ready.emplace_back(match,result.winner,sanctions.rating);
                result.settled=true;
            }
            return true;
        });
    }
    for (auto [match,id,loss]:ready) {
        auto* team=sArenaTeamMgr->GetArenaTeamById(id);
        if (!team) continue;
        auto stats=team->GetStats();
        int delta=std::min(loss,int(stats.Rating));
        stats.Rating-=delta;
        team->SetArenaTeamStats(stats);
        team->SaveToDB();
        team->NotifyStatsChanged();
        LOG_INFO("server","AntiTabani match={} winner={} rating_delta={} new_rating={}",match,id,-delta,stats.Rating);
    }
}

void applyPlayerPenalty(WorldSession* s, Job const& j, Sanctions const& rules) {
    auto* p=s->GetPlayer();
    if (!p || !p->IsInWorld() || p->GetGUID().GetCounter()!=j.character ||
        p->GetInstanceId()!=j.match || zone(p)!=j.area || !j.match) return;
    auto* bg=p->GetBattleground();
    if (!bg || bg->GetInstanceID()!=j.match) return;
    if (j.area==BG && !bg->isArena()) {
        int amount=std::min(rules.honor,int(p->GetHonorPoints()));
        if (amount) p->ModifyHonorPoints(-amount);
        LOG_INFO("server","AntiTabani BG account={} match={} honor_delta={} eject={}",j.account,j.match,-amount,rules.eject);
        if (rules.eject) p->LeaveBattleground(bg);
    } else if (j.area==Arena && bg->isArena() && bg->isRated() && j.team) {
        int amount=std::min(rules.points,int(p->GetArenaPoints()));
        if (amount) p->ModifyArenaPoints(-amount);
        LOG_INFO("server","AntiTabani rated account={} match={} points_delta={}",j.account,j.match,-amount);
    }
}
