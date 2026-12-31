#pragma once
#include "sequence.h"
#include "popup_layout.h"
#include <algorithm>
#include <cmath>

namespace cuantify::fx {

struct GridEditor {
    static constexpr int visible = 16;
    static constexpr float left = 8.0f, cell = (kPopupWidth - 2*left)/visible, width = cell * visible;
    static constexpr Area back{8,4,52,24}, toggle{65,4,88,24}, length{158,4,66,24},
        even{229,4,52,24}, lane{286,4,108,24}, previous{400,4,24,24}, position{428,4,110,24}, next{542,4,24,24},
        copy{570,5,22,22}, paste{594,5,22,22};
    static constexpr Area strip{left,38,width,44}, scroll{left,86,width,10};
    enum Lane { Note, Accent, Level, Gate, Octave, Divide };
    enum Drag { Idle, Resize, Scroll, Paint, Distribute };
    int first = 0;
    Lane field = Note;
    Drag drag = Idle;
    float downX = 0, wheel = 0, offset = 0;
    int originalLength = 0, originalHits = 0, last = -1, brush = 0;

    void move(int start, int count) { first = std::clamp(start, 0, (std::max)(0, count-visible)); }
    Area thumb(int count) const {
        const float unit = width / (std::max)(visible, count);
        return {left + first * unit, scroll.y, unit * visible, scroll.h};
    }
    void scrollTo(float x, int count) {
        move(static_cast<int>(std::lround((x - offset - left) * count / width)), count);
    }
    void changeLane(bool arp, int by) {
        const int count = arp ? 6 : 4;
        field = static_cast<Lane>(((field+by)%count+count)%count);
    }
    int index(float x) const { return first + std::clamp(static_cast<int>((x-left)/cell),0,visible-1); }
    int value(const Hit& h) const {
        switch (field) {
        case Note: return h.note;
        case Accent: return h.accent;
        case Level: return h.level;
        case Gate: return h.gate;
        case Octave: return h.octave;
        case Divide: return h.divisions;
        }
        return 0;
    }
    void paint(Sequence& seq, bool arp, float x, float y, int delta=0) {
        const int i = index(x);
        if (i >= seq.length) return;
        const int old = value(seq.hits[i]);
        const float u = std::clamp((strip.bottom()-y)/30.0f,0.0f,1.0f);
        if (last < 0) {
            if (field == Note) brush = arp ? ((old + (delta ? delta : 1)) % 9 + 9) % 9 : !old;
            if (field == Accent) brush = !old;
        }
        const int a = last < 0 ? i : last;
        for (int j=(std::min)(a,i); j<=(std::max)(a,i); ++j) {
            Hit& h = seq.hits[j];
            if (field!=Note && !h.note) h.note=1;
            switch (field) {
            case Note: h.note=brush; break;
            case Accent: h.accent=brush; break;
            case Level: h.level=std::clamp(delta?old+5*delta:10+int(std::lround(140*u)),10,150); break;
            case Gate: h.gate=std::clamp(delta?old+5*delta:5*int(std::lround(20*u)),0,100); break;
            case Octave: h.octave=std::clamp(delta?old+delta:int(std::lround(4*u))-2,-2,2); break;
            case Divide: h.divisions=std::clamp(delta?old+delta:1+int(std::lround(3*u)),1,4); break;
            }
        }
        seq.enabled = true;
        last = i;
    }
};
} // namespace cuantify::fx
