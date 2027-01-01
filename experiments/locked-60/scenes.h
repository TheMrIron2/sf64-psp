#ifndef SIXTY_SCENES_H
#define SIXTY_SCENES_H

// scenes outside a level use numbers past the last level
enum { SIXTY_TITLE = 101, SIXTY_MAP, SIXTY_OPENING, SIXTY_PROLOGUE };

static inline int Sixty_State(int level) {
    if (level == SIXTY_MAP || level == SIXTY_PROLOGUE) return GSTATE_MAP;
    return level >= SIXTY_TITLE ? GSTATE_TITLE : GSTATE_PLAY;
}

static inline int Sixty_InScene(int level) {
    return gGameState == (GameState) Sixty_State(level) && (level >= SIXTY_TITLE || gCurrentLevel == level);
}

#endif
