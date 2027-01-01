#include "global.h"
#include "scenery360_near.h"
#include "src/psp/adhoc.h"
#include "src/psp/platform.h"
#include "src/psp/input.h"
#include "src/psp/spectate.h"
#include "src/psp/net_stats.h"
#include "src/psp/gu_census.h"
#include "src/psp/frame_interpolation.h"

extern u32 gSysFrameCount;
extern s32 sVsDrawMode, sStartCountdown, sVsWinner, D_80178850[4];
extern s32 sUnlockLandmaster, sUnlockOnFoot, sVsPlayerCount;
extern s32 sPlayerFormOption[4], sPlayerRespawnTimer[4];
extern f32 D_display_801615A8[4], D_display_801615B8[4];
void Versus_InitMatch(void);
void Controller_AddDeadZone(s32 contrNum);
int PspSettings_UseVersusSplit(void);

enum { WORLD_ACTOR, WORLD_ITEM, WORLD_EFFECT, WORLD_SCENERY, WORLD_SOUND };
enum { SOURCE_ACTOR, SOURCE_ITEM, SOURCE_EFFECT, SOURCE_SCENERY, SOURCE_SHOT, SOURCE_PLAYER, SOURCE_DEFAULT, SOURCE_COUNT };

typedef struct {
    u32 magic, schema, bytes, epoch, hostTick;
    s32 frame, allRangeFrame, stage, matchType, points, timeLimit, paused;
    s32 matchStart, matchOver, matchWon, matchState, drawMode, countdown, winner;
    PspVersusResults results;
    s32 inactive[4], cameraLabels[4], bombs[4], pointsScored[4], kills[4][10], countdownTime[3];
    s32 laser[4], reticles[4];
    u16 scores[4];
    s32 lockOn[4][4], charge[4];
    s32 formOption[4], respawn[4], unlocks;
    // the last input sample each guest had applied and its move timers
    u32 inputAck[4];
    u8 moveTimers[4][4];
    f32 fov, viewScale;
    u16 background;
    u8 fillRed, fillGreen, fillBlue, fillAlpha;
    u32 soundSequence, music;
    Player player[4];
    PlayerShot shot[16];
} SpectateWorld;

// the slack covers the masks of a record that does not pack
typedef char SpectateHeaderFits[(sizeof(SpectateWorld) + 1024 < PSP_ADHOC_WORLD_MAX_BYTES) ? 1 : -1];

typedef struct { u16 bytes; u8 type, index; } SpectateRecord;

// a sound the host started or stopped
typedef struct { u32 sequence, tick, id; u8 source, index, token, stop; } SpectateSound;

typedef union { u32 aligned; u8 data[PSP_ADHOC_WORLD_MAX_BYTES]; } SpectateBuffer;
static SpectateBuffer sSnapshots[4];
static SpectateBuffer* sWorld = &sSnapshots[0];
static SpectateBuffer* sWorldPrev = &sSnapshots[1];
static SpectateBuffer* sWorldOlder = &sSnapshots[2];
static SpectateBuffer* sIncoming = &sSnapshots[3];
static union { Player player; Actor actor; Item item; Effect effect; Object object; SpectateSound sound; } sDecode;
static int sBytes, sPoseSamples, sReady, sInvalid;
static volatile int sWatching, sStop;
static u32 sReceivedSequence, sEpoch, sHostEpoch, sLastCapture, sLastUpdate;
static u32 sPoseTick;
// Camera_FollowPlayer keeps a fixed eye-at offset until it hard-cuts to a new
// attacker; a larger offset change between snapshots is that cut, not motion
#define SPECTATE_FOLLOW_CUT_DISTANCE 150.0f
static int sHostNeedsEpoch = 1;
// the host keeps a mask of remote seats and a guest keeps its own slot
static int sSeats, sPlayerSlot;
static u32 sCaptureUs, sCaptureBytes;
static u32 sInputAck[4];
static u32 sInputLead;
#define SPECTATE_REMOTE_BUTTONS \
    (A_BUTTON | B_BUTTON | Z_TRIG | R_TRIG | U_CBUTTONS | D_CBUTTONS | L_CBUTTONS | R_CBUTTONS)
static u32 sCaptureParts[PSP_NET_PART_COUNT];
static const char* volatile sStatus = "Waiting for a world snapshot";
static const char* volatile sInvalidReason;
static int sInvalidIndex;
static u32 sInvalidValue;
static const char* volatile sLoggedReason;
static int sLoggedIndex = -2;

// each snapshot repeats recent sounds so a lost one drops none
#define SPECTATE_SOUNDS 32
#define SPECTATE_SOUND_TICKS 10
static SpectateSound sSounds[SPECTATE_SOUNDS];
static u32 sSoundSequence, sSoundSeen;
static int sRecordStops, sRecordSounds, sPausedSound, sKeepSound;
// sounds of its own ship that the guest heard before the host
#define SPECTATE_ECHOES 16
#define SPECTATE_ECHO_TICKS 20
static struct { u32 id, tick; } sEchoes[SPECTATE_ECHOES];
static int sEchoNext, sPredictingSounds;

static int spectate_reject(const char* reason, int index) {
    sInvalidReason = reason;
    sInvalidIndex = index;
    return 0;
}

static void spectate_zero(void* data, unsigned bytes) {
    __builtin_memset(data, 0, bytes);
}

static f32 spectate_blend(f32 previous, f32 current, f32 alpha) {
    return previous + ((current - previous) * alpha);
}

static void spectate_blend_vec(Vec3f* out, const Vec3f* previous, const Vec3f* current, f32 alpha) {
    out->x = spectate_blend(previous->x, current->x, alpha);
    out->y = spectate_blend(previous->y, current->y, alpha);
    out->z = spectate_blend(previous->z, current->z, alpha);
}

// Headings wrap at 360 degrees, so blend along the shortest arc
static f32 spectate_blend_angle(f32 previous, f32 current, f32 alpha) {
    f32 delta = current - previous;
    while (delta > 180.0f) delta -= 360.0f;
    while (delta < -180.0f) delta += 360.0f;
    return previous + (delta * alpha);
}

#define SPECTATE_OBJECT_TYPES 3
#define SPECTATE_OBJECT_SLOTS 100
typedef struct { Vec3f pos, rot; u16 id; u8 valid, pad; } SpectateObjectState;
static SpectateObjectState sObjectPrev[SPECTATE_OBJECT_TYPES][SPECTATE_OBJECT_SLOTS];

static void spectate_cache_previous_objects(const SpectateWorld* previous) {
    const u8* data = (const u8*) previous;
    int at = sizeof(SpectateWorld);
    spectate_zero(sObjectPrev, sizeof(sObjectPrev));
    if (previous == NULL) return;
    while (at + (int) sizeof(SpectateRecord) <= previous->bytes) {
        SpectateRecord record;
        const Object* obj;
        SpectateObjectState* state;
        memcpy(&record, data + at, sizeof(record));
        at += sizeof(record);
        if (record.bytes > previous->bytes - at) break;
        if ((record.type < SPECTATE_OBJECT_TYPES) && (record.index < SPECTATE_OBJECT_SLOTS)) {
            obj = (const Object*) (data + at);
            state = &sObjectPrev[record.type][record.index];
            state->pos = obj->pos;
            state->rot = obj->rot;
            state->id = obj->id;
            state->valid = 1;
        }
        at += record.bytes;
    }
}

// a slot that held another object must not blend from where that one was
#define SPECTATE_OBJECT_JUMP 600.0f
static u8 sObjectLive[4][200], sObjectWasLive[4][200];

static void spectate_track_object(int type, int index, const Object* old, const Object* now) {
    sObjectLive[type][index] = 1;
    if (sObjectWasLive[type][index] && old->id == now->id &&
        fabsf(old->pos.x - now->pos.x) < SPECTATE_OBJECT_JUMP && fabsf(old->pos.y - now->pos.y) < SPECTATE_OBJECT_JUMP &&
        fabsf(old->pos.z - now->pos.z) < SPECTATE_OBJECT_JUMP) return;
    PspFrameInterpolation_ForgetIdentity(old);
}

static u32 spectate_schema(void) {
    return 0x53570200U ^ sizeof(SpectateWorld) ^ (sizeof(Player) << 12) ^
           (sizeof(Actor) << 4) ^ (sizeof(Effect) << 20) ^ (sizeof(Item) << 8);
}

#define SPECTATE_NATIVE_MAGIC 0x53505731U
#define SPECTATE_PACKED_MAGIC 0x53505732U
#define SPECTATE_FIXED_BYTES __builtin_offsetof(SpectateWorld, player)
#define SPECTATE_SLOT_COUNT 20

typedef char SpectateWordSizes[((sizeof(Player) % 4 == 0) && (sizeof(PlayerShot) % 4 == 0) &&
    (sizeof(sDecode) >= sizeof(PlayerShot)) &&
    (sizeof(SpectateWorld) == SPECTATE_FIXED_BYTES + sizeof(Player) * 4 + sizeof(PlayerShot) * 16)) ? 1 : -1];

// world buffers and record offsets are always word aligned
static u32 spectate_word(const u8* data) {
    return *(const u32*) data;
}

// each mask describes the nonzero words in the next group
static int spectate_pack_record(u32* out, const u32* source, int bytes) {
    const u32* end = source + bytes / 4;
    u32* at = out;
    while (source < end) {
        u32* mask = at++;
        u32 bits = 0;
        int word, count = end - source;
        if (count > 32) count = 32;
        for (word = 0; word < count; word++) {
            u32 value = *source++;
            if (value) { bits |= 1U << word; *at++ = value; }
        }
        *mask = bits;
    }
    return (at - out) * 4;
}

static int spectate_unpack_record(u8* out, const u8* source, int available, int bytes) {
    int group, word, at = 0;
    if (out) spectate_zero(out, bytes);
    for (group = 0; group < bytes; group += 128) {
        u32 mask;
        int count = (bytes - group) / 4;
        if (count > 32) count = 32;
        if (available - at < 4) return -1;
        mask = spectate_word(source + at);
        at += 4;
        if (count < 32 && (mask >> count)) return -1;
        for (word = 0; word < count; word++) if (mask & (1U << word)) {
            if (available - at < 4) return -1;
            if (out) *(u32*) (out + group + word * 4) = spectate_word(source + at);
            at += 4;
        }
    }
    return at;
}

// Dense records remain native and each world carries its own masks
static int spectate_pack(u8* out, const u8* source, int bytes) {
    int slot, from = SPECTATE_FIXED_BYTES, at = SPECTATE_FIXED_BYTES;
    u32 modes = 0;
    u32 players = 0, shots = 0;
    SpectateWorld* packed = (SpectateWorld*) out;
    memcpy(out, source, SPECTATE_FIXED_BYTES);
    for (slot = 0; slot < SPECTATE_SLOT_COUNT; slot++) {
        int native = slot < 4 ? sizeof(Player) : sizeof(PlayerShot);
        int encoded = spectate_pack_record((u32*) (out + at), (const u32*) (source + from), native);
        if (encoded < native) {
            modes |= 1U << slot;
        } else {
            encoded = native;
            memcpy(out + at, source + from, native);
        }
        if (slot < 4) players += encoded;
        else shots += encoded;
        from += native;
        at += encoded;
    }
    if (at + (bytes - from) + 4 >= bytes) return 0;
    memcpy(out + at, source + from, bytes - from);
    at += bytes - from;
    memcpy(out + at, &modes, 4);
    at += 4;
    packed->magic = SPECTATE_PACKED_MAGIC;
    packed->bytes = at;
    sCaptureParts[PSP_NET_HEADER] += 4;
    sCaptureParts[PSP_NET_PLAYERS] = players;
    sCaptureParts[PSP_NET_SHOTS] = shots;
    return at;
}

// Expand backwards so unread records survive without another world buffer
static int spectate_unpack(u8* data, int bytes) {
    SpectateWorld* world = (SpectateWorld*) data;
    int offsets[SPECTATE_SLOT_COUNT + 1];
    int slot, at = SPECTATE_FIXED_BYTES, expanded, tail;
    u32 modes;
    if (bytes < 4 || (bytes & 3) || bytes > PSP_ADHOC_WORLD_MAX_BYTES) return spectate_reject("wire size", bytes);
    if (world->magic == SPECTATE_NATIVE_MAGIC) return bytes;
    if (world->magic != SPECTATE_PACKED_MAGIC) return spectate_reject("bad wire magic", -1);
    if (bytes < (int) SPECTATE_FIXED_BYTES + 4 || bytes > PSP_ADHOC_WORLD_MAX_BYTES ||
        world->bytes != (u32) bytes || world->schema != spectate_schema())
        return spectate_reject("wire header", -1);
    modes = spectate_word(data + bytes - 4);
    if (modes >> SPECTATE_SLOT_COUNT) return spectate_reject("wire modes", -1);
    for (slot = 0; slot < SPECTATE_SLOT_COUNT; slot++) {
        int native = slot < 4 ? sizeof(Player) : sizeof(PlayerShot);
        int available = bytes - 4 - at;
        int encoded;
        offsets[slot] = at;
        if (modes & (1U << slot)) {
            encoded = spectate_unpack_record(NULL, data + at, available, native);
            if (encoded < 0 || encoded >= native) return spectate_reject("wire mask", slot);
        } else encoded = native;
        if (encoded > available) return spectate_reject("wire record", slot);
        at += encoded;
    }
    offsets[SPECTATE_SLOT_COUNT] = at;
    tail = bytes - 4 - at;
    expanded = sizeof(SpectateWorld) + tail;
    if (expanded > PSP_ADHOC_WORLD_MAX_BYTES) return spectate_reject("wire expansion", expanded);
    memmove(data + sizeof(SpectateWorld), data + at, tail);
    at = sizeof(SpectateWorld);
    for (slot = SPECTATE_SLOT_COUNT - 1; slot >= 0; slot--) {
        int native = slot < 4 ? sizeof(Player) : sizeof(PlayerShot);
        at -= native;
        if (modes & (1U << slot)) {
            spectate_unpack_record((u8*) &sDecode, data + offsets[slot],
                                  offsets[slot + 1] - offsets[slot], native);
            memcpy(data + at, &sDecode, native);
        } else memmove(data + at, data + offsets[slot], native);
    }
    world->magic = SPECTATE_NATIVE_MAGIC;
    world->bytes = expanded;
    return expanded;
}

static int spectate_vector(const Vec3f* v) {
    union { f32 f; u32 u; } bits;
    if (!__builtin_isfinite(v->x) || fabsf(v->x) >= 10000000.0f) { bits.f = v->x; sInvalidValue = bits.u; return 0; }
    if (!__builtin_isfinite(v->y) || fabsf(v->y) >= 10000000.0f) { bits.f = v->y; sInvalidValue = bits.u; return 0; }
    if (!__builtin_isfinite(v->z) || fabsf(v->z) >= 10000000.0f) { bits.f = v->z; sInvalidValue = bits.u; return 0; }
    return 1;
}

static int spectate_object(const Object* obj, int type) {
    if (!obj->status || obj->status > OBJ_DYING || !spectate_vector(&obj->pos) ||
        !spectate_vector(&obj->rot)) return 0;
    if (type == WORLD_ACTOR) return obj->id >= OBJ_ACTOR_START && obj->id < OBJ_ACTOR_MAX;
    if (type == WORLD_ITEM) return obj->id >= OBJ_ITEM_START && obj->id < OBJ_ITEM_MAX;
    if (type == WORLD_EFFECT) return obj->id >= OBJ_EFFECT_START && obj->id < OBJ_EFFECT_MAX;
    return obj->id < OBJ_SCENERY_MAX;
}

static int spectate_size(int type) {
    switch (type) {
        case WORLD_ACTOR: return sizeof(Actor);
        case WORLD_ITEM: return sizeof(Item);
        case WORLD_EFFECT: return sizeof(Effect);
        case WORLD_SCENERY: return sizeof(Object);
        case WORLD_SOUND: return sizeof(SpectateSound);
    }
    return 0;
}

static int spectate_source_limit(int source) {
    static const u8 limits[SOURCE_COUNT] = { 60, 20, 100, 200, 16, 4, 1 };
    return limits[source];
}

static f32* spectate_source(int source, int index, Object** object) {
    *object = NULL;
    switch (source) {
        case SOURCE_ACTOR: *object = &gActors[index].obj; return gActors[index].sfxSource;
        case SOURCE_ITEM: *object = &gItems[index].obj; return gItems[index].sfxSource;
        case SOURCE_EFFECT: *object = &gEffects[index].obj; return gEffects[index].sfxSource;
        case SOURCE_SCENERY: *object = &gScenery360[index].obj; return gScenery360[index].sfxSource;
        case SOURCE_SHOT: return gPlayerShots[index].sfxSource;
        case SOURCE_PLAYER: return gPlayer[index].sfxSource;
    }
    return gDefaultSfxSource;
}

static int spectate_sound_valid(const SpectateSound* sound) {
    return sound->source < SOURCE_COUNT && sound->index < spectate_source_limit(sound->source) &&
           sound->token <= 4 && sound->stop <= 1 && sound->id && SFX_BANK(sound->id) < SFX_BANK_MAX;
}

static int spectate_records(const u8* data, int bytes, int commit, f32 alpha) {
    int at = sizeof(SpectateWorld), i;
    u8 seen[5][200];
    spectate_zero(seen, sizeof(seen));
    if (commit) {
        memcpy(sObjectWasLive, sObjectLive, sizeof(sObjectLive));
        spectate_zero(sObjectLive, sizeof(sObjectLive));
        for (i = 0; i < 60; i++) gActors[i].obj.status = OBJ_FREE;
        for (i = 0; i < 20; i++) gItems[i].obj.status = OBJ_FREE;
        for (i = 0; i < 100; i++) gEffects[i].obj.status = OBJ_FREE;
        for (i = 0; i < 200; i++) gScenery360[i].obj.status = OBJ_FREE;
    }
    while (at < bytes) {
        SpectateRecord record;
        ObjectInfo* info = NULL;
        Object* target = NULL;
        int limit;
        if (bytes - at < (int) sizeof(record)) return spectate_reject("record truncated", at);
        memcpy(&record, data + at, sizeof(record));
        at += sizeof(record);
        if (record.type > WORLD_SOUND || record.bytes != spectate_size(record.type) ||
            record.bytes > bytes - at) return spectate_reject("record header", record.type);
        limit = record.type == WORLD_ACTOR ? 60 : record.type == WORLD_ITEM ? 20 :
                record.type == WORLD_EFFECT ? 100 :
                record.type == WORLD_SOUND ? SPECTATE_SOUNDS : 200;
        if (record.index >= limit || seen[record.type][record.index]++)
            return spectate_reject("record index", record.index);
        memcpy(&sDecode, data + at, record.bytes);
        if (record.type == WORLD_SOUND) {
            if (!spectate_sound_valid(&sDecode.sound)) return spectate_reject("record sound", record.index);
            at += record.bytes;
            continue;
        }
        if (!spectate_object(&sDecode.object, record.type))
            return spectate_reject("record object", record.index);
        if (record.type != WORLD_SCENERY) {
            const u8* raw = (const u8*) &sDecode;
            for (i = sizeof(Object); i < (int) (sizeof(Object) + sizeof(ObjectInfo)); i++)
                if (raw[i]) return spectate_reject("record info", record.index);
        }
        if (record.type == WORLD_EFFECT && sDecode.effect.dList)
            return spectate_reject("effect pointer", record.index);
        if (commit) {
            Object* object;
            f32* source = spectate_source(record.type, record.index, &object);
            Vec3f heard = { source[0], source[1], source[2] };
            switch (record.type) {
                case WORLD_ACTOR:
                    target = &gActors[record.index].obj; info = &gActors[record.index].info; break;
                case WORLD_ITEM:
                    target = &gItems[record.index].obj; info = &gItems[record.index].info; break;
                case WORLD_EFFECT:
                    target = &gEffects[record.index].obj; info = &gEffects[record.index].info; break;
                case WORLD_SCENERY:
                    target = &gScenery360[record.index].obj; info = &gScenery360[record.index].info; break;
            }
            spectate_track_object(record.type, record.index, target, &sDecode.object);
            memcpy(target, &sDecode, record.bytes);
            // the host hears this object from another place
            source[0] = heard.x; source[1] = heard.y; source[2] = heard.z;
            Object_SetInfo(info, target->id);
            if ((record.type < SPECTATE_OBJECT_TYPES) && (record.index < SPECTATE_OBJECT_SLOTS)) {
                const SpectateObjectState* state = &sObjectPrev[record.type][record.index];
                if (state->valid && (state->id == target->id)) {
                    Vec3f pos, rot;
                    spectate_blend_vec(&pos, &state->pos, &target->pos, alpha);
                    spectate_blend_vec(&rot, &state->rot, &target->rot, alpha);
                    target->pos = pos;
                    target->rot = rot;
                }
            }
        }
        at += record.bytes;
    }
    return at == bytes ? 1 : spectate_reject("record length", at);
}

static int spectate_valid(const u8* data, int bytes) {
    const SpectateWorld* world = (const SpectateWorld*) data;
    int i, j;
    if (bytes < (int) sizeof(*world)) return spectate_reject("short world", bytes);
    if (world->magic != SPECTATE_NATIVE_MAGIC) return spectate_reject("bad magic", -1);
    if (world->schema != spectate_schema()) return spectate_reject("bad schema", -1);
    if (world->bytes != (u32) bytes) return spectate_reject("bad size", world->bytes);
    if (!world->epoch) return spectate_reject("bad epoch", -1);
    if (world->stage < 0 || world->stage > 2) return spectate_reject("bad stage", world->stage);
    if (world->matchType < 0 || world->matchType > 2) return spectate_reject("bad match type", world->matchType);
    if (world->matchStart < 0 || world->matchStart > 1) return spectate_reject("bad match start", world->matchStart);
    if (world->matchOver < 0 || world->matchOver > 1) return spectate_reject("bad match over", world->matchOver);
    if (world->matchType == VS_MATCH_TIME ? world->points != 10000 :
        (world->points < 1 || world->points > 10)) return spectate_reject("bad points", world->points);
    if (world->paused < 0 || world->paused > 1) return spectate_reject("bad paused", world->paused);
    if (world->matchWon < 0 || world->matchWon > 1) return spectate_reject("bad match won", world->matchWon);
    if (world->matchState < 0 || world->matchState > VS_STATE_20)
        return spectate_reject("bad match state", world->matchState);
    if (!__builtin_isfinite(world->fov) || world->fov < 10 || world->fov > 100)
        return spectate_reject("bad fov", -1);
    if (!__builtin_isfinite(world->viewScale) || world->viewScale < 0.5f || world->viewScale > 1.5f)
        return spectate_reject("bad view scale", -1);
    if (world->drawMode < 0 || world->drawMode > 11) return spectate_reject("bad draw mode", world->drawMode);
    if (world->countdown < 0 || world->countdown > 4) return spectate_reject("bad countdown", world->countdown);
    if (world->drawMode == 2 && world->countdown > 3)
        return spectate_reject("bad countdown draw", world->countdown);
    if (world->music > 255) return spectate_reject("bad music", world->music);
    if (world->unlocks < 0 || world->unlocks > 3) return spectate_reject("bad unlocks", world->unlocks);
    if (world->winner != 99 && (world->winner < 0 || world->winner > 3))
        return spectate_reject("bad winner", world->winner);
    if (!(world->results.bannerX >= 0.0f && world->results.bannerX <= 400.0f) ||
        !(world->results.bannerScale >= 0.0f && world->results.bannerScale <= 1.0f) ||
        !(world->results.upperPanelScale >= 0.0f && world->results.upperPanelScale <= 1.55f) ||
        !(world->results.lowerPanelScale >= 0.0f && world->results.lowerPanelScale <= 0.82f) ||
        !(world->results.menuAlpha >= 0.0f && world->results.menuAlpha <= 255.0f) ||
        world->results.pointsShown < 0 || world->results.pointsShown > 10 ||
        world->results.totalScore < 0 || world->results.totalScore > 4 * 65535 ||
        (world->results.scoreFlash != 0 && world->results.scoreFlash != 0x20) ||
        world->results.menuOption < 0 || world->results.menuOption > 2 ||
        world->results.wipeFrame < 0 || world->results.wipeFrame > 496) {
        return spectate_reject("bad match results", -1);
    }
    for (i = 0; i < 4; i++) {
        const Player* player = &world->player[i];
        if (world->results.scoresShown[i] < 0 || world->results.scoresShown[i] > 65535)
            return spectate_reject("bad result score", i);
        if (player->sfx.srcPos || player->sfx.srcVel) return spectate_reject("player sfx", i);
        if (player->num != i) return spectate_reject("player num", i);
        if (player->state < 0 || player->state >= PLAYERSTATE_MAX) return spectate_reject("player state", i);
        if (player->form < FORM_ARWING || player->form > FORM_ON_FOOT) return spectate_reject("player form", i);
        if (!spectate_vector(&player->pos)) return spectate_reject("player pos", i);
        if (!spectate_vector(&player->cam.eye)) return spectate_reject("player cam eye", i);
        if (!spectate_vector(&player->cam.at)) return spectate_reject("player cam at", i);
        if (!spectate_vector(&player->rot)) return spectate_reject("player rot", i);
        if (!(fabsf(player->aerobaticPitch) <= 360.0f)) return spectate_reject("player aerobatic pitch", i);
        if (world->inactive[i] < 0 || world->inactive[i] > 1) return spectate_reject("player inactive", i);
        if (world->cameraLabels[i] < 0 || world->cameraLabels[i] > 1)
            return spectate_reject("player cam label", i);
        if (world->pointsScored[i] < 0 || world->pointsScored[i] > 10)
            return spectate_reject("player points", i);
        if (world->laser[i] < 0 || world->laser[i] >= LASERS_MAX) return spectate_reject("player laser", i);
        if (world->reticles[i] < 0 || world->reticles[i] > 1) return spectate_reject("player reticle", i);
        if (world->charge[i] < 0 || world->charge[i] > 100) return spectate_reject("player charge", i);
        if (world->formOption[i] < 0 || world->formOption[i] > 3) return spectate_reject("player form option", i);
        if (world->respawn[i] < 0 || world->respawn[i] > 150) return spectate_reject("player respawn", i);
        for (j = 0; j < 4; j++) {
            if (world->lockOn[i][j] < 0 || world->lockOn[i][j] > 100) return spectate_reject("player lock", i);
            if (world->moveTimers[i][j] > 5) return spectate_reject("player move timer", i);
        }
        for (j = 0; j < 10; j++) {
            if (world->kills[i][j] < 0 || world->kills[i][j] > 3) return spectate_reject("player kills", i);
        }
    }
    for (i = 0; i < 16; i++) {
        if (world->shot[i].obj.status > SHOT_HITMARK) return spectate_reject("shot status", i);
        if (world->shot[i].obj.id > PLAYERSHOT_GFOX_LASER) return spectate_reject("shot id", i);
        if (!spectate_vector(&world->shot[i].obj.pos)) return spectate_reject("shot pos", i);
        if (!spectate_vector(&world->shot[i].obj.rot)) return spectate_reject("shot rot", i);
    }
    return spectate_records(data, bytes, 0, 0.0f);
}

#define WORLD_ARRAY(field, global) memcpy(world->field, global, sizeof(world->field))
#define APPLY_ARRAY(global, field) memcpy(global, world->field, sizeof(world->field))

// Blend every continuous field the arwing/tank/on-foot model transform reads.
// pos.z is a path coordinate; trueZpos is the position actually drawn.
static void spectate_blend_player(Player* out, const Player* previous, const Player* current, f32 alpha) {
    int i;
    // Never interpolate across a respawn or form change: the host teleports and
    // rebuilds the player, so the in-between pose is meaningless
    if ((previous->form != current->form) || (previous->state != current->state) ||
        PspFrameInterpolation_IsArenaJump(&previous->pos, &current->pos) ||
        PspFrameInterpolation_IsArenaJump(&previous->cam.eye, &current->cam.eye) ||
        PspFrameInterpolation_IsArenaJump(&previous->cam.at, &current->cam.at)) return;
    if (current->state != PLAYERSTATE_ACTIVE && current->state != PLAYERSTATE_U_TURN &&
        current->state != PLAYERSTATE_DOWN) {
        // Standby views only contribute their camera. Blend the follow motion,
        // but take the hard cut to a new attacker/offset whole
        f32 dx = (current->cam.eye.x - current->cam.at.x) - (previous->cam.eye.x - previous->cam.at.x);
        f32 dy = (current->cam.eye.y - current->cam.at.y) - (previous->cam.eye.y - previous->cam.at.y);
        f32 dz = (current->cam.eye.z - current->cam.at.z) - (previous->cam.eye.z - previous->cam.at.z);
        if ((dx * dx + dy * dy + dz * dz) < (SPECTATE_FOLLOW_CUT_DISTANCE * SPECTATE_FOLLOW_CUT_DISTANCE)) {
            spectate_blend_vec(&out->cam.eye, &previous->cam.eye, &current->cam.eye, alpha);
            spectate_blend_vec(&out->cam.at, &previous->cam.at, &current->cam.at, alpha);
            out->camRoll = spectate_blend(previous->camRoll, current->camRoll, alpha);
        }
        return;
    }
    spectate_blend_vec(&out->pos, &previous->pos, &current->pos, alpha);
    out->trueZpos = spectate_blend(previous->trueZpos, current->trueZpos, alpha);
    out->zPath = spectate_blend(previous->zPath, current->zPath, alpha);
    spectate_blend_vec(&out->rot, &previous->rot, &current->rot, alpha);
    spectate_blend_vec(&out->rot_104, &previous->rot_104, &current->rot_104, alpha);
    out->yRot_114 = spectate_blend_angle(previous->yRot_114, current->yRot_114, alpha);
    out->xRot_120 = spectate_blend(previous->xRot_120, current->xRot_120, alpha);
    out->aerobaticPitch = spectate_blend_angle(previous->aerobaticPitch, current->aerobaticPitch, alpha);
    out->bankAngle = spectate_blend_angle(previous->bankAngle, current->bankAngle, alpha);
    out->rockAngle = spectate_blend(previous->rockAngle, current->rockAngle, alpha);
    out->zRotBank = spectate_blend(previous->zRotBank, current->zRotBank, alpha);
    out->zRotBarrelRoll = spectate_blend_angle(previous->zRotBarrelRoll, current->zRotBarrelRoll, alpha);
    out->damageShake = spectate_blend(previous->damageShake, current->damageShake, alpha);
    out->xShake = spectate_blend(previous->xShake, current->xShake, alpha);
    out->yBob = spectate_blend(previous->yBob, current->yBob, alpha);
    spectate_blend_vec(&out->cam.eye, &previous->cam.eye, &current->cam.eye, alpha);
    spectate_blend_vec(&out->cam.at, &previous->cam.at, &current->cam.at, alpha);
    out->camRoll = spectate_blend(previous->camRoll, current->camRoll, alpha);
    spectate_blend_vec(&out->groundPos, &previous->groundPos, &current->groundPos, alpha);
    out->groundRotY = spectate_blend(previous->groundRotY, current->groundRotY, alpha);
    out->barrelRollAlpha = (s32) (spectate_blend((f32) previous->barrelRollAlpha, (f32) current->barrelRollAlpha,
                                                 alpha) + 0.5f);
    for (i = 0; i < (int) (sizeof(out->jointTable) / sizeof(out->jointTable[0])); i++) {
        spectate_blend_vec(&out->jointTable[i], &previous->jointTable[i], &current->jointTable[i], alpha);
    }
}

static void spectate_apply(const SpectateWorld* previous, const SpectateWorld* world, f32 alpha) {
    int i, j;
    memcpy(gPlayer, world->player, sizeof(world->player));
    memcpy(gPlayerShots, world->shot, sizeof(world->shot));
    if (previous != NULL) {
        for (i = 0; i < 4; i++) {
            spectate_blend_player(&gPlayer[i], &previous->player[i], &world->player[i], alpha);
        }
        for (i = 0; i < 16; i++) {
            if ((previous->shot[i].obj.status == SHOT_ACTIVE) && (world->shot[i].obj.status == SHOT_ACTIVE) &&
                (previous->shot[i].obj.id == world->shot[i].obj.id)) {
                spectate_blend_vec(&gPlayerShots[i].obj.pos, &previous->shot[i].obj.pos, &world->shot[i].obj.pos,
                                   alpha);
                spectate_blend_vec(&gPlayerShots[i].obj.rot, &previous->shot[i].obj.rot, &world->shot[i].obj.rot,
                                   alpha);
            }
        }
    }
    for (i = 0; i < 4; i++) {
        gPlayer[i].sfx.srcPos = gPlayer[i].sfxSource;
        gPlayer[i].sfx.srcVel = gPlayer[i].sfxVel;
    }
    spectate_cache_previous_objects(previous);
    spectate_records((const u8*) world, world->bytes, 1, alpha);
    APPLY_ARRAY(gPlayerInactive, inactive); APPLY_ARRAY(D_80178850, cameraLabels);
    APPLY_ARRAY(gBombCount, bombs); APPLY_ARRAY(gVsPoints, pointsScored); APPLY_ARRAY(gVsKills, kills);
    APPLY_ARRAY(gVsCountdown, countdownTime); APPLY_ARRAY(gLaserStrength, laser);
    APPLY_ARRAY(gShowReticles, reticles); APPLY_ARRAY(gPlayerScores, scores);
    // glare follows the views drawn here because the host may not draw them
    for (i = 0, sVsPlayerCount = 0; i < 4; i++) {
        sVsPlayerCount += !world->inactive[i];
        for (j = 0; j < 4; j++) {
            // restart the marker animation that the host starts with its beam
            if (world->lockOn[j][i] && !gVsLockOnTimers[j][i]) {
                D_display_801615A8[i] = 300.0f;
                D_display_801615B8[i] = 3.0f;
            }
        }
    }
    APPLY_ARRAY(gVsLockOnTimers, lockOn); APPLY_ARRAY(gChargeTimers, charge);
    APPLY_ARRAY(sPlayerFormOption, formOption); APPLY_ARRAY(sPlayerRespawnTimer, respawn);
    sUnlockLandmaster = world->unlocks & 1; sUnlockOnFoot = world->unlocks >> 1;
    gGameFrameCount = world->frame;
    gAllRangeFrameCount = world->allRangeFrame;
    gFovY = world->fov; gNextVsViewScale = gVsViewScale = world->viewScale;
    gBgColor = world->background;
    gVsMatchStart = world->matchStart; gVsMatchOver = world->matchOver;
    gVsMatchWon = world->matchWon; gVsMatchState = world->matchState;
    sVsDrawMode = world->drawMode; sStartCountdown = world->countdown; sVsWinner = world->winner;
    Versus_ApplyResults(&world->results);
    gFillScreenRed = world->fillRed; gFillScreenGreen = world->fillGreen;
    gFillScreenBlue = world->fillBlue; gFillScreenAlpha = world->fillAlpha;
    gPlayState = world->paused ? PLAY_PAUSE : PLAY_UPDATE;
    gCamCount = 4;
    gVersusMode = true;
    gDrawMode = DRAW_PLAY;
}

static void spectate_playout(const SpectateWorld* latest) {
    const SpectateWorld* previous = NULL;
    const SpectateWorld* sample = latest;
    const SpectateWorld* older = (const SpectateWorld*) sWorldOlder->data;
    const SpectateWorld* prior = (const SpectateWorld*) sWorldPrev->data;
    u32 delay = sPlayerSlot ? 1 : 2;
    u32 target = latest->hostTick - delay;
    f32 alpha = 1.0f;

    // advance by a simulation tick even when packets arrive in bursts
    if (latest->paused || (s32) (target - sPoseTick) > 4) {
        sPoseTick = latest->paused ? latest->hostTick : target;
    } else if ((s32) (latest->hostTick - sPoseTick) > 0) {
        sPoseTick++;
    }

    if (sPoseSamples >= 2 && !latest->paused) {
        previous = prior;
        if ((s32) (sPoseTick - prior->hostTick) <= 0) {
            sample = prior;
            previous = sPoseSamples == 3 ? older : NULL;
        }
        if (previous != NULL && !previous->paused && sample->hostTick != previous->hostTick) {
            s32 offset = sPoseTick - previous->hostTick;
            u32 span = sample->hostTick - previous->hostTick;
            if (offset <= 0) {
                sample = previous;
                previous = NULL;
            } else if ((u32) offset < span) {
                alpha = (f32) offset / (f32) span;
            }
        }
    }
    spectate_apply(previous, sample, alpha);
    PspCensus_Event(12, latest->hostTick, sPoseTick, sample->hostTick, sample->matchState,
                    sample->player[sPlayerSlot].state, latest->inputAck[sPlayerSlot],
                    (u32) (alpha * 256.0f), sPoseSamples);
    if (!sample->paused && PspNetStats_Active()) {
        u64 pose = (u64) sample->hostTick * 256;
        if (alpha < 1.0f) {
            pose = (u64) previous->hostTick * 256 +
                   (u64) ((sample->hostTick - previous->hostTick) * (alpha * 256.0f));
        }
        PspNetStats_SetWatchPose(sample->epoch, (u32) (pose >> 8), pose & 255);
    }
}

// a seated guest runs its own ship ahead of the snapshot through every input
// sample the host has yet to apply
#define PREDICT_MAX_TICKS 12
#define PREDICT_KEEP_ERROR 0.8f
#define PREDICT_SNAP_DISTANCE 600.0f
#define PREDICT_SHOT_TICKS 40.0f
static Player sPredicted;
static int sPredictValid;
static u32 sPredictSequence, sPredictUs;
static struct { Vec3f pos, eye, at; f32 yaw; } sPredictError;
// the shots of the guest are flown ahead with its ship
typedef struct { PlayerShot shot[16]; s32 charge, bombs, lock[4]; } SpectateGuns;
static SpectateGuns sPredictedGuns, sSampleGuns;
static PlayerShot sShownShots[16];
static int sBombFlying;
static Vec3f sTargetMotion[4];

static void spectate_add_vec(Vec3f* out, const Vec3f* add, f32 scale) {
    out->x += add->x * scale;
    out->y += add->y * scale;
    out->z += add->z * scale;
}

static int spectate_far(const Vec3f* offset, f32 limit) {
    return fabsf(offset->x) > limit || fabsf(offset->y) > limit || fabsf(offset->z) > limit;
}

// how far each opponent moves in a tick
static void spectate_find_target_motion(void) {
    const SpectateWorld* world = (const SpectateWorld*) sWorld->data;
    const SpectateWorld* previous = (const SpectateWorld*) sWorldPrev->data;
    u32 span = world->hostTick - previous->hostTick;
    int i;
    spectate_zero(sTargetMotion, sizeof(sTargetMotion));
    if (sPoseSamples < 2 || previous->paused || span - 1 >= 4) return;
    for (i = 0; i < 4; i++) {
        const Player* now = &world->player[i];
        const Player* old = &previous->player[i];
        if (now->state != old->state || now->form != old->form ||
            PspFrameInterpolation_IsArenaJump(&old->pos, &now->pos)) continue;
        sTargetMotion[i].x = (now->pos.x - old->pos.x) / span;
        sTargetMotion[i].y = (now->pos.y - old->pos.y) / span;
        sTargetMotion[i].z = (now->trueZpos - old->trueZpos) / span;
    }
}

static void spectate_place_targets(int slot, u32 ticks) {
    const SpectateWorld* world = (const SpectateWorld*) sWorld->data;
    int i;
    for (i = 0; i < 4; i++) {
        if (i == slot) continue;
        gPlayer[i].pos.x = world->player[i].pos.x + sTargetMotion[i].x * ticks;
        gPlayer[i].pos.y = world->player[i].pos.y + sTargetMotion[i].y * ticks;
        gPlayer[i].trueZpos = world->player[i].trueZpos + sTargetMotion[i].z * ticks;
    }
}

static void spectate_load_guns(int slot, const SpectateGuns* guns) {
    int i;
    memcpy(gPlayerShots, guns->shot, sizeof(guns->shot));
    gChargeTimers[slot] = guns->charge;
    gBombCount[slot] = guns->bombs;
    for (i = 0; i < 4; i++) gVsLockOnTimers[i][slot] = guns->lock[i];
}

static void spectate_store_guns(int slot, SpectateGuns* guns) {
    int i;
    memcpy(guns->shot, gPlayerShots, sizeof(guns->shot));
    guns->charge = gChargeTimers[slot];
    guns->bombs = gBombCount[slot];
    for (i = 0; i < 4; i++) guns->lock[i] = gVsLockOnTimers[i][slot];
}

static void spectate_load_host_guns(int slot, const SpectateWorld* world) {
    int i;
    memcpy(gPlayerShots, world->shot, sizeof(world->shot));
    gChargeTimers[slot] = world->charge[slot];
    gBombCount[slot] = world->bombs[slot];
    for (i = 0; i < 4; i++) gVsLockOnTimers[i][slot] = world->lockOn[i][slot];
}

static int spectate_sound_skipped(u32 id) {
    // the guest makes these itself
    return id == NA_SE_NONE || id == NA_SE_BOMB_CHARGE || id == NA_SE_PAUSE_ON ||
           id == NA_SE_VIEW_MOVE_IN || id == NA_SE_VIEW_MOVE_OUT;
}

static void spectate_record_sound(u32 id, const f32* source, u8 token, int stop) {
    const struct { const void* data; u32 stride; } tables[SOURCE_DEFAULT] = {
        { gActors, sizeof(gActors[0]) }, { gItems, sizeof(gItems[0]) }, { gEffects, sizeof(gEffects[0]) },
        { gScenery360, sizeof(gScenery360[0]) }, { gPlayerShots, sizeof(gPlayerShots[0]) }, { gPlayer, sizeof(gPlayer[0]) },
    };
    SpectateSound* sound;
    int kind, index = 0;
    if (spectate_sound_skipped(id)) return;
    for (kind = 0; kind < SOURCE_DEFAULT; kind++) {
        uintptr_t offset = (uintptr_t) source - (uintptr_t) tables[kind].data;
        if (tables[kind].data && offset < tables[kind].stride * spectate_source_limit(kind)) {
            index = offset / tables[kind].stride;
            break;
        }
    }
    if (kind == SOURCE_DEFAULT && source != gDefaultSfxSource) return;
    if (++sSoundSequence == 0) sSoundSequence++;
    sound = &sSounds[sSoundSequence % SPECTATE_SOUNDS];
    sound->sequence = sSoundSequence; sound->tick = gSysFrameCount; sound->id = id;
    sound->source = kind; sound->index = index; sound->token = token; sound->stop = stop;
}

void PspSpectate_OnPlaySfx(u32 id, const f32* source, u8 token) {
    if (sRecordSounds) spectate_record_sound(id, source, token, 0);
    if (sPredictingSounds) {
        sEchoes[sEchoNext].id = id;
        sEchoes[sEchoNext].tick = gSysFrameCount;
        sEchoNext = (sEchoNext + 1) % SPECTATE_ECHOES;
    }
}

void PspSpectate_OnStopSfx(u32 id, const f32* source, u8 token) {
    if (sRecordStops) spectate_record_sound(id, source, token, 1);
}

// true when the guest already heard this from its own prediction
static int spectate_take_echo(u32 id) {
    int i;
    for (i = 0; i < SPECTATE_ECHOES; i++) {
        int at = (sEchoNext + i) % SPECTATE_ECHOES;
        if (sEchoes[at].id != id || gSysFrameCount - sEchoes[at].tick > SPECTATE_ECHO_TICKS) continue;
        sEchoes[at].id = NA_SE_NONE;
        return 1;
    }
    return 0;
}

static void spectate_play_sound(const SpectateSound* sound) {
    Object* object;
    f32* source = spectate_source(sound->source, sound->index, &object);
    int own = sPlayerSlot && (sound->source == SOURCE_PLAYER ? sound->index == sPlayerSlot :
                              sound->source == SOURCE_SHOT && sound->token == sPlayerSlot);
    if (sound->stop) {
        // the guest ends the flight of its own bomb
        if (!own || sound->id != NA_SE_SMART_BOMB_SHOT) Audio_KillSfxBySourceAndId(source, sound->id);
        return;
    }
    if (own && spectate_take_echo(sound->id)) return;
    if (object) Object_SetSfxSourceToPos(source, &object->pos);
    if (sound->id == NA_SE_SMART_BOMB_SHOT && sound->token < 4) {
        Audio_InitBombSfx(sound->token, 1);
        Audio_PlayBombFlightSfx(sound->token, source);
    } else AUDIO_PLAY_SFX(sound->id, source, sound->token);
}

// plays each sound once when its tick is on screen
static void spectate_play_sounds(const SpectateWorld* world) {
    const u8* data = (const u8*) world;
    int at = sizeof(*world);
    if (world->paused != sPausedSound) {
        sPausedSound = world->paused;
        Audio_PlayPauseSfx(sPausedSound);
    }
    while (at < (int) world->bytes) {
        SpectateRecord record;
        SpectateSound sound;
        memcpy(&record, data + at, sizeof(record));
        at += sizeof(record);
        if (record.type == WORLD_SOUND) {
            memcpy(&sound, data + at, sizeof(sound));
            if ((s32) (sound.sequence - sSoundSeen) > 0) {
                if ((s32) (sound.tick - sPoseTick) > 0) return;
                // a missed stop would leave a sound running for good
                if (sound.sequence != sSoundSeen + 1) Audio_KillAllSfx();
                sSoundSeen = sound.sequence;
                spectate_play_sound(&sound);
            }
        }
        at += record.bytes;
    }
}

static void spectate_follow_music(u32 music) {
    if (music == Audio_GetRequestedBgm()) return;
    if (music == (SEQ_ID_NONE & 0xFF)) SEQCMD_STOP_SEQUENCE(SEQ_PLAYER_BGM, 10);
    else if (music > SEQ_ID_VOICE && music < SEQ_ID_MAX) AUDIO_PLAY_BGM(music | SEQ_FLAG);
}

// leaves no sound of the old scene behind and no volume turned down
static void spectate_change_scene(int state) {
    if (sPausedSound) Audio_PlayPauseSfx(0);
    sPausedSound = 0;
    Audio_KillAllSfx();
    sKeepSound = 1;
    gNextGameState = state;
}

int PspSpectate_KeepsSound(void) {
    int keep = sKeepSound;
    sKeepSound = 0;
    return keep;
}

// the bomb of the guest ends its own flight
static void spectate_sound_bomb(int slot) {
    const PlayerShot* shot = &gPlayerShots[15];
    int live = shot->obj.status == SHOT_ACTIVE && shot->sourceId == slot;
    int flying = live && (shot->obj.id == PLAYERSHOT_LOCK_ON ||
                          (shot->obj.id == PLAYERSHOT_BOMB && !shot->unk_5C));
    if (sBombFlying && !flying) {
        if (live && shot->obj.id == PLAYERSHOT_BOMB) Audio_PlayBombExplodeSfx(slot, gPlayerShots[15].sfxSource);
        else Audio_KillSfxBySourceAndId(gPlayerShots[15].sfxSource, NA_SE_SMART_BOMB_SHOT);
    }
    sBombFlying = flying;
}

// swap the late shots of the snapshot for the predicted ones
static void spectate_show_shots(int slot, const Vec3f* error) {
    int i, j;
    for (i = 0; i < 16; i++) {
        if (PlayerShot_IsPredicted(&gPlayerShots[i], slot)) gPlayerShots[i].obj.status = SHOT_FREE;
    }
    for (i = 0; i < 16; i++) {
        const PlayerShot* shot = &sPredictedGuns.shot[i];
        if (!PlayerShot_IsPredicted(shot, slot)) continue;
        // homing shots and bombs replace their own last blast
        if (shot->obj.id == PLAYERSHOT_LOCK_ON && gPlayerShots[i].sourceId == slot)
            gPlayerShots[i].obj.status = SHOT_FREE;
        for (j = i; gPlayerShots[j].obj.status != SHOT_FREE;) {
            j = (j + 1) & 15;
            if (j == i) return;
        }
        gPlayerShots[j] = *shot;
        if (shot->obj.id == PLAYERSHOT_BOMB && shot->unk_5C) continue;
        spectate_add_vec(&gPlayerShots[j].obj.pos, error,
                         shot->timer < PREDICT_SHOT_TICKS ? shot->timer / PREDICT_SHOT_TICKS : 1.0f);
    }
}

// a slot that holds another shot must not blend with the last one
static void spectate_track_shots(void) {
    int i;
    for (i = 0; i < 16; i++) {
        const PlayerShot* old = &sShownShots[i];
        const PlayerShot* now = &gPlayerShots[i];
        if (now->obj.status == SHOT_FREE) continue;
        if (old->obj.status != now->obj.status || old->obj.id != now->obj.id || old->sourceId != now->sourceId ||
            now->timer > old->timer || old->timer - now->timer > 8)
            PspFrameInterpolation_ForgetIdentity(&now->obj);
    }
    memcpy(sShownShots, gPlayerShots, sizeof(sShownShots));
}

// runs the ship in its real slot so the sound sources keep their addresses
static void spectate_predict_step(int slot, u32 sequence, int sound) {
    s32 frame = gGameFrameCount;
    OSContPad hold = gControllerHold[slot], press = gControllerPress[slot];
    PspAdhocInput now, before;
    PspAdhoc_GetInput(sequence, &now);
    PspAdhoc_GetInput(sequence - 1, &before);
    now.button &= SPECTATE_REMOTE_BUTTONS;
    gControllerHold[slot].button = now.button;
    gControllerHold[slot].stick_x = now.stickX;
    gControllerHold[slot].stick_y = now.stickY;
    gControllerPress[slot].button = now.button & ~before.button;
    Controller_AddDeadZone(slot);
    gGameFrameCount = ((const SpectateWorld*) sWorld->data)->frame + sequence -
                      ((const SpectateWorld*) sWorld->data)->inputAck[slot];
    spectate_place_targets(slot, sequence - ((const SpectateWorld*) sWorld->data)->inputAck[slot]);
    Player_Predict(&gPlayer[slot], sound);
    PlayerShot_Predict(slot);
    gGameFrameCount = frame;
    gControllerHold[slot] = hold;
    gControllerPress[slot] = press;
}

// keep showing the old prediction and let the difference fade
static void spectate_predict_error(const Player* shown, const Player* actual) {
    spectate_add_vec(&sPredictError.pos, &shown->pos, 1.0f);
    spectate_add_vec(&sPredictError.pos, &actual->pos, -1.0f);
    spectate_add_vec(&sPredictError.eye, &shown->cam.eye, 1.0f);
    spectate_add_vec(&sPredictError.eye, &actual->cam.eye, -1.0f);
    spectate_add_vec(&sPredictError.at, &shown->cam.at, 1.0f);
    spectate_add_vec(&sPredictError.at, &actual->cam.at, -1.0f);
    sPredictError.yaw = spectate_blend_angle(0.0f, sPredictError.yaw + shown->yRot_114 - actual->yRot_114, 1.0f);
    // a respawn or the edge of the arena is a cut
    if (shown->form != actual->form || spectate_far(&sPredictError.pos, PREDICT_SNAP_DISTANCE) ||
        spectate_far(&sPredictError.eye, PREDICT_SNAP_DISTANCE)) spectate_zero(&sPredictError, sizeof(sPredictError));
}

static void spectate_predict(int fresh) {
    const SpectateWorld* world = (const SpectateWorld*) sWorld->data;
    const Player* base;
    Player* player;
    Vec3f error, targets[4];
    f32 flash, targetZ[4];
    int i, usable, slot = sPlayerSlot;
    u32 newest = PspAdhoc_InputSequence(), started = PspNetStats_NowUs(), ahead;
    f32 keep = PREDICT_KEEP_ERROR;

    sInputLead = sPredictUs = 0;
    if (!slot) {
        sPredictValid = sBombFlying = 0;
        return;
    }
    base = &world->player[slot];
    player = &gPlayer[slot];
    ahead = newest - world->inputAck[slot];
    usable = world->inputAck[slot] && (s32) ahead >= 0 && !world->paused && world->matchStart && !world->matchOver &&
             world->matchState < VS_STATE_5 && (base->state == PLAYERSTATE_ACTIVE || base->state == PLAYERSTATE_U_TURN);
    if (!usable) {
        gMuzzleFlashScale[slot] = 0.0f;
        if (base->state != PLAYERSTATE_DOWN) spectate_zero(&sPredictError, sizeof(sPredictError));
        else if (sPredictValid) spectate_predict_error(&sPredicted, player);
        sPredictValid = 0;
    } else {
        if (base->form == FORM_ON_FOOT) {
            Scenery360_FindActive();
        }
        if (!sPredictValid) spectate_zero(&sPredictError, sizeof(sPredictError));
        for (i = 0; i < 4; i++) {
            targets[i] = gPlayer[i].pos;
            targetZ[i] = gPlayer[i].trueZpos;
        }
        spectate_store_guns(slot, &sSampleGuns);
        // a stalled network holds the ship after a while
        if (sPredictValid && newest != sPredictSequence && ahead <= PREDICT_MAX_TICKS) {
            *player = sPredicted;
            spectate_load_guns(slot, &sPredictedGuns);
            sPredictingSounds = 1;
            spectate_predict_step(slot, newest, 1);
            sPredictingSounds = 0;
            spectate_store_guns(slot, &sPredictedGuns);
            sPredicted = *player;
        }
        if (!sPredictValid || fresh) {
            *player = *base;
            player->sfx.srcPos = player->sfxSource;
            player->sfx.srcVel = player->sfxVel;
            gLoopDownTimers[slot] = world->moveTimers[slot][0]; gLoopBoostTimers[slot] = world->moveTimers[slot][1];
            gUturnDownTimers[slot] = world->moveTimers[slot][2]; gUturnBrakeTimers[slot] = world->moveTimers[slot][3];
            spectate_find_target_motion();
            spectate_load_host_guns(slot, world);
            // the flash belongs to the tick that was just played
            flash = gMuzzleFlashScale[slot];
            for (i = ahead < PREDICT_MAX_TICKS ? ahead : PREDICT_MAX_TICKS; i > 0; i--)
                spectate_predict_step(slot, newest - i + 1, 0);
            gMuzzleFlashScale[slot] = flash;
            spectate_store_guns(slot, &sPredictedGuns);
            if (sPredictValid) spectate_predict_error(&sPredicted, player);
            sPredicted = *player;
        }
        for (i = 0; i < 4; i++) {
            if (i == slot) continue;
            gPlayer[i].pos = targets[i];
            gPlayer[i].trueZpos = targetZ[i];
        }
        spectate_load_guns(slot, &sSampleGuns);
        gChargeTimers[slot] = sPredictedGuns.charge;
        gBombCount[slot] = sPredictedGuns.bombs;
        *player = sPredicted;
        sPredictSequence = newest;
        sPredictValid = 1;
        sInputLead = ahead;
    }
    spectate_add_vec(&player->pos, &sPredictError.pos, 1.0f);
    player->trueZpos += sPredictError.pos.z;
    spectate_add_vec(&player->groundPos, &sPredictError.pos, 1.0f);
    player->groundPos.y -= sPredictError.pos.y;
    spectate_add_vec(&player->cam.eye, &sPredictError.eye, 1.0f);
    spectate_add_vec(&player->cam.at, &sPredictError.at, 1.0f);
    player->yRot_114 += sPredictError.yaw;
    error = sPredictError.pos;
    sPredictError.pos.x *= keep; sPredictError.pos.y *= keep; sPredictError.pos.z *= keep;
    sPredictError.eye.x *= keep; sPredictError.eye.y *= keep; sPredictError.eye.z *= keep;
    sPredictError.at.x *= keep; sPredictError.at.y *= keep; sPredictError.at.z *= keep;
    sPredictError.yaw *= keep;
    if (usable) spectate_show_shots(slot, &error);
    sPredictingSounds = 1;
    spectate_sound_bomb(slot);
    sPredictingSounds = 0;
    if (!usable) return;
    sPredictUs = PspNetStats_NowUs() - started;
}

void PspSpectate_Start(void) {
    if (sWatching) return;
    sWatching = 1; sStop = sReady = sInvalid = sBytes = sPoseSamples = 0;
    sPlayerSlot = sPredictValid = sBombFlying = 0;
    sReceivedSequence = sEpoch = 0;
    sPoseTick = 0;
    sInvalidReason = NULL; sInvalidIndex = -1; sInvalidValue = 0;
    sLoggedReason = NULL; sLoggedIndex = -2;
    sLastUpdate = PspPlatform_GetViCount();
    sStatus = "Loading the host world";
}

void PspSpectate_Stop(void) { sStop = 1; }
int PspSpectate_IsWatching(void) { return sWatching; }

// the slot that fills the screen or minus one for all four views
int PspSpectate_FullViewSlot(void) {
    if (gGameState != GSTATE_PLAY || gCurrentLevel != LEVEL_VERSUS || !gVersusMode || gCamCount != 4) return -1;
    if (sWatching && !sReady) return -1;
    return PspSettings_UseVersusSplit() ? -1 : sPlayerSlot;
}

int PspSpectate_PlayerSlot(void) {
    return sWatching && sReady ? sPlayerSlot : 0;
}

int PspSpectate_CanSendInput(void) {
    PspAdhocView view;
    if (PspSpectate_PlayerSlot()) return 1;
    PspAdhoc_GetView(&view);
    // the setup screen takes no buttons but each packet brings back its state
    return view.state == PSP_ADHOC_CONNECTED && view.slot > 0 &&
           (view.hostPhase == PSP_ADHOC_HOST_STAGE ||
            (view.hostPhase == PSP_ADHOC_HOST_HANDICAP && (view.handicapSlots & (1 << view.slot))));
}

// seats stay fixed for a match so call this before the players are created
void PspSpectate_SeatPlayers(void) {
    PspAdhocView view;
    int slot;
    if (sWatching) return;
    PspAdhoc_GetView(&view);
    sSeats = view.state == PSP_ADHOC_HOSTING ? view.playerSlots : 0;
    for (slot = 1; slot < 4; slot++) {
        int seated = (sSeats >> slot) & 1;
        gPlayerInactive[slot] = !seated;
        gControllerPlugged[slot] = seated;
    }
}

// every guest that was seated for this match has gone
int PspSpectate_GuestsLeft(void) {
    PspAdhocView view;
    if (sWatching || !sSeats) return 0;
    PspAdhoc_GetView(&view);
    return view.state != PSP_ADHOC_HOSTING || !(view.playerSlots & sSeats);
}

static void spectate_clear_seats(void) {
    int slot;
    for (slot = 1; slot < 4; slot++) if (sSeats & (1 << slot)) gControllerPlugged[slot] = 0;
    sSeats = 0;
}

void PspSpectate_FillRemotePads(OSContPad* pads) {
    PspAdhocInput input;
    int handicap = Option_VersusHandicapActive();
    int slot;
    for (slot = 1; slot < 4; slot++) {
        sInputAck[slot] = 0;
        if (!(sSeats & (1 << slot))) continue;
        PspAdhoc_ReadInput(slot, &input, &sInputAck[slot]);
        pads[slot].errno = 0;
        if (handicap) {
            pads[slot].button = input.button & (A_BUTTON | B_BUTTON | L_JPAD | R_JPAD);
        } else if (gGameState == GSTATE_PLAY && gVsMatchState < VS_STATE_5) {
            pads[slot].button = input.button & SPECTATE_REMOTE_BUTTONS;
            if (gVsMatchState == VS_STATE_2 || (gPlayer && gPlayer[slot].state == PLAYERSTATE_VS_STANDBY)) {
                pads[slot].button |= input.button & (U_JPAD | L_JPAD | R_JPAD);
            }
        } else {
            continue;
        }
        pads[slot].stick_x = input.stickX;
        pads[slot].stick_y = input.stickY;
    }
}

const char* PspSpectate_Status(void) { return sStatus; }

void PspSpectate_BeforeGame(void) {
    PspAdhocView view;
    const SpectateWorld* world = (const SpectateWorld*) sWorld->data;
    int bytes;
    u32 measureStarted;
    sRecordSounds = sRecordStops = !sWatching && gGameState == GSTATE_PLAY && gCurrentLevel == LEVEL_VERSUS && gVersusMode;
    if (!sWatching) {
        if (gGameState != GSTATE_PLAY || gCurrentLevel != LEVEL_VERSUS || gPlayState == PLAY_INIT)
            sHostNeedsEpoch = 1;
        if (sSeats && !Option_VersusHandicapActive() && gGameState != GSTATE_VS_INIT && gGameState != GSTATE_PLAY)
            spectate_clear_seats();
        return;
    }
    PspAdhoc_GetView(&view);
    if (sStop || view.state != PSP_ADHOC_CONNECTED) {
        PspInput_RequireRelease();
        sWatching = sStop = sReady = sPlayerSlot = sPredictValid = 0;
        sStatus = "Spectating ended";
        PspAdhoc_Stop();
        gCamCount = 1;
        gVersusMode = false;
        gVsMatchStart = false;
        gPlayerGlareAlphas[0] = 0;
        spectate_change_scene(GSTATE_MENU);
        gOptionMenuStatus = OPTION_WAIT;
        return;
    }
    bytes = PspAdhoc_ReadWorld(sIncoming->data, sizeof(sIncoming->data), &sReceivedSequence);
    if (bytes) {
        const SpectateWorld* incoming = (const SpectateWorld*) sIncoming->data;
        measureStarted = PspNetStats_NowUs();
        sInvalidReason = NULL;
        sInvalidIndex = -1;
        sInvalidValue = 0;
        bytes = spectate_unpack(sIncoming->data, bytes);
        sInvalid = !bytes || !spectate_valid(sIncoming->data, bytes);
        if (!sInvalid && sEpoch && incoming->epoch != sEpoch && (s32) (incoming->epoch - sEpoch) <= 0) {
            sInvalid = 1;
            sInvalidReason = "stale epoch";
        } else if (!sInvalid && sEpoch && incoming->epoch == sEpoch &&
                   (incoming->stage != gVersusStage || incoming->matchType != gVsMatchType)) {
            sInvalid = 1;
            sInvalidReason = "stage changed";
        }
        PspNetStats_Time(PSP_NET_VALIDATE, measureStarted);
        if (sInvalid) {
            PspNetStats_Add(PSP_NET_REJECTED, 1);
            if (sInvalidReason != sLoggedReason || sInvalidIndex != sLoggedIndex) {
                sLoggedReason = sInvalidReason;
                sLoggedIndex = sInvalidIndex;
                PspPlatform_LogValue(sInvalidReason ? sInvalidReason : "invalid snapshot",
                                     (u32) (sInvalidIndex + 1));
                PspPlatform_LogValue("invalid value bits", sInvalidValue);
            }
            bytes = 0;
        } else {
            SpectateBuffer* recycled = sWorldOlder;
            sWorldOlder = sWorldPrev;
            sWorldPrev = sWorld;
            sWorld = sIncoming;
            sIncoming = recycled;
            world = (const SpectateWorld*) sWorld->data;
            sBytes = bytes;
            sLastUpdate = PspPlatform_GetViCount();
            if (sPoseSamples < 3) sPoseSamples++;
            if (world->epoch != sEpoch) {
                sEpoch = world->epoch;
                sPoseSamples = 1;
                sPoseTick = world->hostTick;
                sReady = sPredictValid = 0;
                gCamCount = 1;
                gVersusMode = false;
                gPlayerGlareAlphas[0] = 0;
                gVersusStage = world->stage; gVsMatchType = world->matchType;
                gVsPointsToWin = world->points; gVsTimeTrialLimit = world->timeLimit;
                spectate_change_scene(GSTATE_VS_INIT);
                gOptionMenuStatus = OPTION_UPDATE;
                sStatus = "Loading the host arena";
                return;
            }
        }
    }
    if (view.hostPhase != PSP_ADHOC_HOST_PLAYING && view.hostPhase != PSP_ADHOC_HOST_PAUSED)
        spectate_follow_music(view.hostMusic);
    else if (sReady) spectate_follow_music(world->music);
    if (!sBytes) {
        sStatus = view.hostPhase == PSP_ADHOC_HOST_HANDICAP ? "Host is setting handicaps" :
                  view.hostPhase == PSP_ADHOC_HOST_STAGE ? "Host is choosing match settings" :
                  "Loading the host world";
        return;
    }
    if (gGameState == GSTATE_PLAY && gCurrentLevel == LEVEL_VERSUS &&
        (gPlayState == PLAY_UPDATE || gPlayState == PLAY_PAUSE) && gPlayer && gScenery360) {
        measureStarted = PspNetStats_NowUs();
        if (!sReady) {
            APPLY_ARRAY(gPlayerInactive, inactive);
            Versus_InitMatch();
            sSoundSeen = world->soundSequence;
            spectate_zero(sEchoes, sizeof(sEchoes));
            if (sPoseSamples >= 2) {
                sPoseTick = ((const SpectateWorld*) sWorldPrev->data)->hostTick - 1;
            }
        }
        sReady = 1;
        sPlayerSlot = view.slot && !world->inactive[view.slot] ? view.slot : 0;
        spectate_playout(world);
        spectate_predict(bytes != 0);
        spectate_track_shots();
        spectate_play_sounds(world);
        PspNetStats_Time(PSP_NET_APPLY, measureStarted);
        sStatus = sInvalid ? (sInvalidReason ? sInvalidReason : "Dropped incompatible or invalid snapshot") :
                  PspPlatform_GetViCount() - sLastUpdate > 60 ? "Waiting for world updates" :
                  view.hostPhase == PSP_ADHOC_HOST_SETUP ? "Host is choosing match settings" :
                  world->paused ? (sPlayerSlot ? "Playing - host paused" : "Watching - host paused") :
                  world->matchOver ? "Match ended" :
                  sPlayerSlot ? "Playing in the host game" :
                  view.slot ? "Watching - you join the next match" : "Watching the host game";
    }
}

int PspSpectate_OverrideSimulation(void) {
    if (!sWatching || gGameState != GSTATE_PLAY ||
        (gPlayState != PLAY_UPDATE && gPlayState != PLAY_PAUSE)) return 0;
    if (!sReady) gDrawMode = DRAW_NONE;
    return 1;
}

static int spectate_append(int at, int type, int index, const void* source) {
    SpectateRecord record;
    int bytes = spectate_size(type);
    if (at + (int) sizeof(record) + bytes > PSP_ADHOC_WORLD_MAX_BYTES) return -1;
    record.bytes = bytes; record.type = type; record.index = index;
    memcpy(sWorld->data + at, &record, sizeof(record));
    at += sizeof(record);
    memcpy(sWorld->data + at, source, bytes);
    if (type < WORLD_SCENERY) spectate_zero(sWorld->data + at + sizeof(Object), sizeof(ObjectInfo));
    sCaptureParts[type == WORLD_SOUND ? PSP_NET_HEADER : PSP_NET_ACTORS + type] += sizeof(record) + bytes;
    return at + bytes;
}

static void spectate_capture(void) {
    PspAdhocView view;
    SpectateWorld* world = (SpectateWorld*) sWorld->data;
    u32 vi = PspPlatform_GetViCount();
    u32 measureStarted;
    int wireBytes;
    int i, at = sizeof(*world);
    if (sWatching || gGameState != GSTATE_PLAY || gCurrentLevel != LEVEL_VERSUS ||
        !gPlayer || !gScenery360 || (gPlayState != PLAY_UPDATE && gPlayState != PLAY_PAUSE) ||
        gVsViewScale < 0.5f) return;
    PspAdhoc_GetView(&view);
    if (view.state != PSP_ADHOC_HOSTING || !view.peerCount) return;
    // a lone seated guest gets every tick because it steers by what it sees
    if (vi - sLastCapture < (sSeats && view.peerCount == 1 ? 2U : 4U)) return;
    for (i = 0; i < 4; i++) if (gPlayer[i].num != i) return;
    sLastCapture = vi;
    measureStarted = PspNetStats_NowUs();
    spectate_zero(sCaptureParts, sizeof(sCaptureParts));
    sCaptureParts[PSP_NET_HEADER] = sizeof(*world) - sizeof(world->player) - sizeof(world->shot);
    sCaptureParts[PSP_NET_PLAYERS] = sizeof(world->player);
    sCaptureParts[PSP_NET_SHOTS] = sizeof(world->shot);
    if (!sHostEpoch || sHostNeedsEpoch) {
        if (++sHostEpoch == 0) sHostEpoch++;
        sHostNeedsEpoch = 0;
    }
    spectate_zero(world, sizeof(*world));
    world->magic = SPECTATE_NATIVE_MAGIC; world->schema = spectate_schema(); world->epoch = sHostEpoch;
    world->hostTick = gSysFrameCount;
    world->frame = gGameFrameCount; world->allRangeFrame = gAllRangeFrameCount; world->stage = gVersusStage; world->matchType = gVsMatchType;
    world->points = gVsPointsToWin; world->timeLimit = gVsTimeTrialLimit;
    world->paused = gPlayState == PLAY_PAUSE;
    // gVsMatchStart is an int bool and is incremented to 2 once the match begins
    world->matchStart = gVsMatchStart != 0; world->matchOver = gVsMatchOver != 0;
    world->matchWon = gVsMatchWon != 0; world->matchState = gVsMatchState;
    world->drawMode = sVsDrawMode; world->countdown = sStartCountdown; world->winner = sVsWinner;
    Versus_GetResults(&world->results);
    world->fov = gFovY; world->viewScale = gVsViewScale; world->background = gBgColor;
    world->fillRed = gFillScreenRed; world->fillGreen = gFillScreenGreen;
    world->fillBlue = gFillScreenBlue; world->fillAlpha = gFillScreenAlpha;
    WORLD_ARRAY(inactive, gPlayerInactive); WORLD_ARRAY(cameraLabels, D_80178850);
    WORLD_ARRAY(bombs, gBombCount); WORLD_ARRAY(pointsScored, gVsPoints); WORLD_ARRAY(kills, gVsKills);
    WORLD_ARRAY(countdownTime, gVsCountdown); WORLD_ARRAY(laser, gLaserStrength);
    WORLD_ARRAY(reticles, gShowReticles); WORLD_ARRAY(scores, gPlayerScores);
    WORLD_ARRAY(lockOn, gVsLockOnTimers); WORLD_ARRAY(charge, gChargeTimers);
    WORLD_ARRAY(inputAck, sInputAck);
    for (i = 0; i < 4; i++) {
        world->moveTimers[i][0] = gLoopDownTimers[i]; world->moveTimers[i][1] = gLoopBoostTimers[i];
        world->moveTimers[i][2] = gUturnDownTimers[i]; world->moveTimers[i][3] = gUturnBrakeTimers[i];
    }
    WORLD_ARRAY(formOption, sPlayerFormOption); WORLD_ARRAY(respawn, sPlayerRespawnTimer);
    world->soundSequence = sSoundSequence; world->music = Audio_GetRequestedBgm();
    world->unlocks = (sUnlockLandmaster != 0) | ((sUnlockOnFoot != 0) << 1);
    memcpy(world->player, gPlayer, sizeof(world->player));
    memcpy(world->shot, gPlayerShots, sizeof(world->shot));
    for (i = 0; i < 4; i++) world->player[i].sfx.srcPos = world->player[i].sfx.srcVel = NULL;
    for (i = 0; i < 60 && at >= 0; i++) if (gActors[i].obj.status)
        at = spectate_append(at, WORLD_ACTOR, i, &gActors[i]);
    for (i = 0; i < 20 && at >= 0; i++) if (gItems[i].obj.status)
        at = spectate_append(at, WORLD_ITEM, i, &gItems[i]);
    for (i = 0; i < 100 && at >= 0; i++) if (gEffects[i].obj.status && !gEffects[i].dList)
        at = spectate_append(at, WORLD_EFFECT, i, &gEffects[i]);
    for (i = 0; i < 200 && at >= 0; i++) if (gScenery360[i].obj.status)
        at = spectate_append(at, WORLD_SCENERY, i, &gScenery360[i].obj);
    for (i = SPECTATE_SOUNDS - 1; i >= 0 && at >= 0; i--) {
        const SpectateSound* sound = &sSounds[(sSoundSequence - i) % SPECTATE_SOUNDS];
        int next;
        if (!sound->sequence || sound->sequence != sSoundSequence - i ||
            gSysFrameCount - sound->tick > SPECTATE_SOUND_TICKS) continue;
        // a full snapshot goes without its sounds
        next = spectate_append(at, WORLD_SOUND, SPECTATE_SOUNDS - 1 - i, sound);
        if (next < 0) break;
        at = next;
    }
    if (at < 0) {
        PspNetStats_Capture(0, sCaptureParts, measureStarted);
        return;
    }
    world->bytes = at;
    wireBytes = spectate_pack(sWorldPrev->data, sWorld->data, at);
    PspNetStats_Add(PSP_NET_CAPTURE_NATIVE_BYTES, at);
    PspNetStats_Add(wireBytes ? PSP_NET_PACKED_CAPTURE : PSP_NET_NATIVE_CAPTURE, 1);
    PspAdhoc_PublishWorld(wireBytes ? sWorldPrev->data : sWorld->data, wireBytes ? wireBytes : at);
    sCaptureBytes = wireBytes ? wireBytes : at;
    PspNetStats_Capture(sCaptureBytes, sCaptureParts, measureStarted);
    sCaptureUs = PspNetStats_NowUs() - measureStarted;
}

void PspSpectate_Capture(void) {
    sCaptureUs = sCaptureBytes = 0;
    spectate_capture();
    // guests draw the world too and make the sounds of drawing themselves
    sRecordSounds = 0;
    if (gGameState == GSTATE_PLAY && gCurrentLevel == LEVEL_VERSUS) {
        // role is solo then host then guest
        PspCensus_Event(11, sWatching ? 2 : sHostEpoch && !sHostNeedsEpoch, PspSpectate_FullViewSlot(), sSeats,
                        sPlayerSlot, sCaptureUs, sCaptureBytes, sInputLead, sPredictUs);
    }
}
