#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef struct { unsigned frame; int dy; } flower_pose_t;
static inline flower_pose_t flower_pose(uint32_t milliseconds, bool response, bool offline) {
    unsigned tick=milliseconds/200;
    static const int offsets[]={0,1,2,1,0,-1,-2,-1};
    unsigned frame=offline?0:tick%30==29?1:tick%16<4?2:tick%16>=8 && tick%16<12?3:0;
    if(response) frame=tick%2?2:3;
    return (flower_pose_t){frame,offsets[tick%8]};
}
