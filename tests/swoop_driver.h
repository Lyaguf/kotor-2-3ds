#pragma once

enum Course { TELOS, NAR_SHADDAA, ONDERON, COURSE_COUNT };
typedef struct {
    const char *track, *hub, *waypoint, *prefix;
} SwoopCourse;
extern const SwoopCourse courses[COURSE_COUNT];
void swoopCountdown(void);
void driveSwoop(enum Course course);
