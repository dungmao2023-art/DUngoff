// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <array>
#include <sstream>
#include <string>
#include <string_view>
namespace update {
// Accepted only after isolated executable exits successfully and the
// installed version and executable hash have been independently checked.
inline bool validRecoveryHealthReport(std::string_view text, std::string_view expectedVersion,
                                     bool requireVersion) {
    if(text.empty()||text.size()>65536||expectedVersion.empty())return false;
    std::istringstream stream{std::string(text)};
    std::string line;
    bool engine=false,version=false;
    std::array<bool,4> seen{};
    constexpr std::array<std::string_view,4> names={"Word","Excel","PowerPoint","PDF"};
    auto number=[](std::string_view s){
        if(s.empty()||s.size()>12)return false;
        for(char c:s)if(c<'0'||c>'9')return false;
        return true;
    };
    while(std::getline(stream,line)){
        if(!line.empty()&&line.back()=='\r')line.pop_back();
        if(line.empty())return false;
        std::istringstream words(line);
        std::string tag,a,b,c,d,extra;
        if(!(words>>tag>>a))return false;
        if(tag=="APP_VERSION"){
            if(version||a!=expectedVersion||(words>>extra))return false;
            version=true;continue;
        }
        if(tag=="ENGINE_START_MS"){
            if(engine||!number(a)||(words>>extra))return false;
            engine=true;continue;
        }
        if(tag!="PASS"||!(words>>b>>c>>d)||(words>>extra)||!engine)return false;
        unsigned idx=0;while(idx<names.size()&&names[idx]!=a)++idx;
        if(idx==names.size()||seen[idx])return false;
        const std::string_view first=b,repeat=c;
        constexpr std::string_view fp="first_ms=",rp="repeat_ms=";
        if(first.substr(0,fp.size())!=fp||repeat.substr(0,rp.size())!=rp||
           !number(first.substr(fp.size()))||!number(repeat.substr(rp.size()))||
           d!="no_hidden_documents=1")return false;
        seen[idx]=true;
    }
    return engine&&(!requireVersion||version)&&seen[0]&&seen[1]&&seen[2]&&seen[3];
}
} // namespace update
