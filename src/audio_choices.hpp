#pragma once
#include <algorithm>
#include <vector>

namespace bmd {
// Values are the stored Mixing IDs, not positions in the shortened UI list.
inline std::vector<int> audio_mixing_choices(int channels) {
    if(channels==1)return {2};
    if(channels==2)return {0,2};
    if(channels<=0)return {0};
    return {0,1,2,3,4};
}
inline int audio_mixing_choice(int channels,int requested) {
    const auto choices=audio_mixing_choices(channels);
    return std::find(choices.begin(),choices.end(),requested)!=choices.end()?requested:choices.front();
}
inline const char* audio_mixing_label(int value) {
    static const char* names[]={"Standard stereo","Front L/R only","Mono - same on L/R","Dolby Surround","Dolby Pro Logic II"};
    return value>=0&&value<5?names[value]:names[0];
}
}
