#pragma once

enum class Ap01KnobAction : unsigned { Status=1, Press=10, Left=0x13, Right=0x14 };
enum class Ap01KnobResult { Ok, Busy, WindowUnavailable, Timeout, Unknown };

struct Ap01KnobSnapshot {
    int before=-1, after=-1;
    bool visible=false, awake=false, animationIdle=false;
};

struct ap01_window;
bool ap01WindowKnob(ap01_window &,Ap01KnobAction,Ap01KnobSnapshot &);
