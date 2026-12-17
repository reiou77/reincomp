#pragma once
#include "control_bindings.h"
#include <cstdio>
#include <string>

namespace control_hints {
inline std::string label(int key) {
    if (key>='a' && key<='z') return std::string(1,char(key-'a'+'A'));
    if (key>='0' && key<='9') return std::string(1,char(key));
    if (key>=282 && key<=293) return "F"+std::to_string(key-281);
    switch (key) {
        case 9:return "Tab";
        case 13:return "Ent";
        case 32:return "Spc";
        case 280:return "PgU";
        case 281:return "PgD";
        case 304:return "Shf";
        default:return "-";
    }
}
template<typename View>
void refresh(View &view,const char *text) {
    ControlBindings b;
    cb_parse(&b,text);
    const auto key=[&](int code){ return label(cb_key(&b,CB_REALTIME,code)); };
    const auto button=[&](int code){
        static const char *names[]={"-","X","Y","B","LB","RB","LT","RT","L3","R3","Menu","D-U","D-R","A","D-L","D-D"};
        return names[cb_pad(&b,CB_REALTIME,code)];
    };
    auto &kb=view.keyboard;
    const std::string move=key('w')+key('a')+key('s')+key('d');
    std::snprintf(kb.move,sizeof kb.move,"%s",move.size()>7 ? "Arrows" : move.c_str());
    std::snprintf(kb.attack,sizeof kb.attack,"%s/LMB",key('j').c_str());
    std::snprintf(kb.dodge,sizeof kb.dodge,"%s/RMB",key('k').c_str());
    std::snprintf(kb.target,sizeof kb.target,"%s",key('t').c_str());
    std::snprintf(kb.change,sizeof kb.change,"%s / %s",key('q').c_str(),key('e').c_str());
    auto &pad=view.padPrompts;
    std::snprintf(pad.attack,sizeof pad.attack,"%s",button(1));
    std::snprintf(pad.dodge,sizeof pad.dodge,"%s",button(3));
    std::snprintf(pad.target,sizeof pad.target,"%s",button(9));
    std::snprintf(pad.change,sizeof pad.change,"%s / %s",button(4),button(5));
    std::snprintf(pad.cue,sizeof pad.cue,"%s   DODGE",button(3));
    view.promptsChanged=true;
}
} // namespace control_hints
