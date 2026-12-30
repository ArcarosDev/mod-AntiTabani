// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <map>
#include <tuple>
#include <deque>
#include <vector>
namespace tabani {
using Id = std::uint32_t;
using Time = std::int64_t;
enum Zone { WorldPvP, BG, Arena };
inline int minute(std::string const& s) {
    if (s.size()!=5 || s[2]!=':' || s[0]<'0' || s[0]>'2' || s[3]<'0' || s[3]>'5' ||
        s[1]<'0' || s[1]>'9' || s[4]<'0' || s[4]>'9') return -1;
    int m=((s[0]-'0')*10+s[1]-'0')*60+(s[3]-'0')*10+s[4]-'0';
    return m<1440?m:-1;
}
inline int localMinute(Time epoch,int offset) { return int(((epoch/60+offset)%1440+1440)%1440); }
struct Schedule {
    int mode=0, start=1320, end=600;
    bool valid() const { return mode>=0 && mode<=2 && start>=0 && end>=0 && start!=end; }
    bool open(int now) const {
        if (!mode || !valid()) return true;
        bool inside=start<end ? (start<=now && now<end) : (now>=start || now<end);
        return mode==1 ? !inside : inside;
    }
};
// Day 0 = Sunday. Each interval applies to the selected local calendar day.
inline int weekday(Time epoch,int offset) { return int(((epoch/60+offset)/1440+4)%7); }
inline int bgIndex(int type) {
    switch(type) { case 1:return 6; case 2:return 7; case 3:return 8; case 7:return 9;
      case 9:return 10; case 30:return 11; case 32:return 12; default:return 0; }
}
struct Policy {
    int mode=0, window=900, response=45, strikesTTL=86400, kick=2, ban=4, hours=24;
    std::array<int,3> limit{6,9,5};
    bool valid() const {
        return mode>=0 && mode<=3 && window>=120 && window<=7200 && response>=5 && response<=120 &&
            strikesTTL>=window && strikesTTL<=604800 && kick>=2 && ban>kick && ban<=20 && hours>=1 && hours<=720 &&
            std::all_of(limit.begin(),limit.end(),[](int v){return v==0 || (v>=4 && v<=50);});
    }
};
enum Action { None, Review, Warn, Kick, Ban, Capacity };
struct Result { Action action=None; int kills=0, strikes=0; };
using Pair=std::tuple<Id,Id,Zone,Id>;
struct Run { Time first=0,last=0; int count=0; std::vector<Id> matches; };
struct Engine {
    Policy p;
    std::map<Pair,Run> runs;
    std::map<Pair,Time> replies;
    std::map<Pair,std::deque<Time>> history;
    static constexpr unsigned Max=32768;
    Time overflowUntil=-1;
    void prune(Time now) {
        std::erase_if(replies,[&](auto const& v){return now-v.second>p.response;});
        std::erase_if(runs,[&](auto const& v){return now-v.second.first>=p.window;});
        std::erase_if(history,[&](auto const& v){return now-v.second.back()>=p.strikesTTL;});
    }
    void damage(Id from,Id to,Zone z,Time now) {
        if (!p.limit[z] || !from || !to || from==to) return;
        Pair k{from,to,z,0};
        if (replies.size()>=Max && !replies.count(k)) {overflowUntil=now+p.response; return;}
        replies[k]=now;
    }
    Result kill(Id a,Id b,Zone z,Time now,Id match,Id team=0,Id opponent=0) {
        int need=p.limit[z];
        if (!need || !a || !b || a==b) return {};
        Pair k{a,b,z,team}, reverse{b,a,z,opponent};
        auto hit=replies.find({b,a,z,0});
        bool fought=hit!=replies.end() && now-hit->second<=p.response;
        runs.erase(reverse);
        if (fought || now<=overflowUntil) {runs.erase(k); return {now<=overflowUntil?Capacity:None};}
        if (z==Arena && !match) return {};
        if (runs.size()>=Max && !runs.count(k)) return {Capacity};
        auto& r=runs[k];
        if (!r.count || now-r.first>=p.window) r={now,now,0,{}};
        if (r.count && now-r.last<5) return {};
        if (z==Arena) {
            if (std::find(r.matches.begin(),r.matches.end(),match)!=r.matches.end()) return {};
            r.matches.push_back(match);
        }
        r.last=now;
        if (++r.count<need) return {};
        runs.erase(k);
        if (history.size()>=Max && !history.count(k)) return {Capacity};
        auto& h=history[k];
        while (!h.empty() && now-h.front()>=p.strikesTTL) h.pop_front();
        if (!h.empty() && now-h.back()<p.window) return {};
        if (h.size()==20) h.pop_front();
        h.push_back(now);
        int n=int(h.size());
        Action act=p.mode==0?Review:Warn;
        if (p.mode>=2 && n>=p.kick) act=Kick;
        if (p.mode==3 && n>=p.ban) act=Ban;
        return {act,need,n};
    }
};
}
