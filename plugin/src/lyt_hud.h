#ifndef FL_LYT_HUD_H
#define FL_LYT_HUD_H
#include <string.h>
#include <stdbool.h>
#include <stdint.h>

// lyt_ems_hud 1.0.1: numeric columns 1..3, names 4/8, oldest-to-newest feed 9..14.
typedef struct { char slot[15][128]; } LytHud;
enum { LYT_RANK_HOLD_MS=150, LYT_HANDOFF_MS=350 };
typedef struct { uint64_t feed, rank; unsigned type; } LytTiming;
typedef struct {
    char name[32], lines[6][128];
    unsigned used, pending, confirmed;
    // One sound per newly accepted feed row, independent of rank refresh.
    unsigned fresh[6], fresh_count, played_mask;
    int total;
    uint64_t shot, sampled;
    LytTiming rows[6], settled[6];
    uint64_t ranks[6];
    unsigned rank_delta;
    bool r99;
} LytTrack;

static const char *lyt_row(const char *s, unsigned row, char out[128])
{
    for (unsigned i = 0; i < row; ++i) {
        s = strchr(s, '\n');
        if (!s) return NULL;
        ++s;
    }
    size_t n = strcspn(s, "\n");
    memcpy(out, s, n);
    out[n] = 0;
    return out;
}

static int lyt_rank(const LytHud *hud, const char *name)
{
    const char *const titles[] = {"特感\n", "丧尸\n", "友伤\n", "名字\n"};
    for (unsigned i = 0; i < 4; ++i)
        if (strncmp(hud->slot[i+1], titles[i], strlen(titles[i]))) return -1;
    if (!*name || strlen(name) >= 32 || strpbrk(name, "\r\n") || strstr(name, "  ")) return -1;
    int score = -1;
    for (unsigned i = 1; i <= 16; ++i) {
        char row[128], a[128], b[128];
        bool value = lyt_row(hud->slot[1], i, row) != NULL;
        bool primary = lyt_row(hud->slot[4], i, a) != NULL;
        if (!value || !primary) return value == primary ? score : -1;
        if (i == 16) return -1;
        const char *who = a;
        if (!strcmp(a, " ")) {
            if (!lyt_row(hud->slot[8], i, b)) return -1;
            who = b;
        }
        if (strcmp(who, name)) continue;
        if (score >= 0) return -1;
        const char *p = row;
        while (*p == ' ') ++p;
        if (!*p) return -1;
        score = 0;
        while (*p) {
            if (*p < '0' || *p > '9' || score > 999) return -1;
            score = score * 10 + (*p++ - '0');
        }
    }
    return -1;
}

static const char *const lyt_si_names[] = {"Smoker","Boomer","Hunter","Spitter","Jockey","Charger"};

typedef struct {
    uint64_t at[6];
    unsigned type[6], next;
} LytSounds;

static void lyt_remember_sound(LytSounds *s, unsigned type, uint64_t now)
{
    unsigned i = s->next++ % 6;
    s->type[i] = type;
    s->at[i] = now;
}

// Only bridge the short HUD -> native handoff, never mute a different type or boss.
static bool lyt_consume_sound(LytSounds *s, unsigned type, uint64_t now)
{
    if (!type) return false;
    for (unsigned i = 0; i < 6; ++i) {
        if (s->type[i] == type && now - s->at[i] <= LYT_HANDOFF_MS) {
            s->type[i] = 0;
            return true;
        }
    }
    return false;
}

static unsigned lyt_special_for(const char *line, const char *name, bool r99)
{
    size_t n = strlen(name);
    if (strncmp(line, name, n) || strncmp(line+n, "  ", 2)) return false;
    const char *p = line+n+2;
    if (!strncmp(p, "→‖ ", strlen("→‖ "))) p += strlen("→‖ ");
    if (!strncmp(p, "→⊙ ", strlen("→⊙ "))) p += strlen("→⊙ ");
    // lyt_ems_hud.sp g_sKillType[2] (smg/smg_silenced) vs g_sKillType[3] (rifle/rifle_ak47).
    const char *icon = r99 ? "⌐╤═─  " : "︻╦╦═─  ";
    const size_t icon_len = strlen(icon);
    if (strncmp(p, icon, icon_len)) return false;
    p += icon_len;
    for (unsigned i = 0; i < 6; ++i)
        if (!strcmp(p, lyt_si_names[i])) return i + 1;
    return false;
}

static inline unsigned lyt_special(const char *line, const char *name)
{
    return lyt_special_for(line, name, false);
}

// Never spend a rank increment alone. One second scoreboard refresh; allow short
// packet skew, then wait for native death events before committing any credits.
static unsigned lyt_sample_for(LytTrack *t, const LytHud *hud, const char *name, int total, uint64_t now, bool r99)
{
    if (total >= 0 && strlen(name) >= sizeof(t->name)) total = -1;
    t->fresh_count = t->rank_delta = 0;
    unsigned count = 0;
    while (count < 6 && hud->slot[9+count][0]) ++count;
    bool reset = total < 0 || !t->name[0] || strcmp(t->name, name) || t->r99 != r99 ||
                 now - t->sampled > 1600 || total < t->total;
    if (reset) {
        memset(t, 0, sizeof(*t));
        if (total < 0) return 0;
        strcpy(t->name, name);
        t->r99 = r99;
    }
    unsigned keep = count < t->used ? count : t->used;
    while (keep) {
        unsigned i = 0;
        while (i < keep && !strcmp(t->lines[t->used-keep+i], hud->slot[9+i])) ++i;
        if (i == keep) break;
        --keep;
    }
    // Age each feed row independently. A later kill cannot spend an older row's wait.
    while (t->pending && now - t->rows[0].feed > 1800) {
        --t->pending;
        memmove(t->rows,t->rows+1,t->pending*sizeof(*t->rows));
        t->played_mask >>= 1;
    }
    while (t->confirmed && now - t->ranks[0] > 300) {
        --t->confirmed;
        memmove(t->ranks,t->ranks+1,t->confirmed*sizeof(*t->ranks));
    }
    if (!reset && t->shot && now - t->shot <= 650) {
        for (unsigned i = keep; i < count; ++i) {
            const unsigned type = lyt_special_for(hud->slot[9+i], name, r99);
            if (!type || t->pending >= 6) continue;
            t->rows[t->pending]=(LytTiming){.feed=now,.type=type};
            t->fresh[t->fresh_count++] = type;
            ++t->pending;
        }
    }
    if (!reset && total > t->total && (t->pending || (t->shot && now - t->shot <= 650))) {
        unsigned delta = (unsigned)(total - t->total);
        if (delta <= 6) {
            t->rank_delta=delta;
            for(unsigned i=0;i<delta && t->confirmed<6;i++) t->ranks[t->confirmed++]=now;
        }
    }
    t->total = total;
    t->used = count;
    t->sampled = now;
    for (unsigned i = 0; i < count; ++i)
        strcpy(t->lines[i], hud->slot[9+i]);
    unsigned paired=0;
    for(unsigned i=0;i<t->pending && paired<t->confirmed;i++)
        if(!t->rows[i].rank) t->rows[i].rank=t->ranks[paired++];
    if(paired) {
        t->confirmed-=paired;
        memmove(t->ranks,t->ranks+paired,t->confirmed*sizeof(*t->ranks));
    }
    unsigned credits=0;
    while(credits<t->pending && t->rows[credits].rank &&
          now-t->rows[credits].feed>=LYT_RANK_HOLD_MS) ++credits;
    if(credits) {
        memcpy(t->settled,t->rows,credits*sizeof(*t->rows));
        t->pending-=credits;
        memmove(t->rows,t->rows+credits,t->pending*sizeof(*t->rows));
    }
    return credits;
}

static inline unsigned lyt_sample(LytTrack *t, const LytHud *hud, const char *name, int total, uint64_t now)
{
    return lyt_sample_for(t, hud, name, total, now, false);
}
// Pending rows form a FIFO. Include this sample's credits until their sounds
// have been dispatched; a failed enqueue can still fall back at settlement.
static unsigned lyt_sound_mask(LytTrack *t, unsigned credits, unsigned sent)
{
    unsigned first_new = t->pending + credits - t->fresh_count;
    t->played_mask |= sent << first_new;
    unsigned played = t->played_mask & ((1u << credits) - 1);
    t->played_mask >>= credits;
    return played;
}
#endif

