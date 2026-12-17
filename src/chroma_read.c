// Chroma data from a beatmap file: see chroma_read.h. One pass over the text, no tree (beatmap files reach 31 MB).
//
// Value rules follow PC (CustomJSONData CustomData.TryGet / GetColor, Chroma CustomDataTypes.cs): JSON integers are
// longs, decimals doubles. A numeric value converts to the wanted type (Convert.ChangeType); any other value must
// already be of that type, else the cast throws and the object's Chroma data is dropped. null counts as absent.

#include "chroma_read.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---- JSON cursor ---------------------------------------------------------------------------------------------------

typedef struct Cur {
    const char *p, *end;
    int bad; // syntax error seen
} Cur;

enum { JV_ABSENT, JV_NULL, JV_BOOL, JV_LONG, JV_DOUBLE, JV_STRING, JV_ARRAY, JV_OBJECT };

typedef struct JV {
    int t;
    int64_t l;          // JV_LONG, JV_BOOL (0/1)
    double d;           // JV_DOUBLE
    const char *s, *e;  // JV_STRING: the text between the quotes (escapes undecoded); JV_ARRAY/OBJECT: [ ... ] / { ... }
} JV;

// Decimal integer with optional sign; 0 if it fits in int64 (and *end points past it), -1 on overflow or no digits.
// (No errno: the PS4 libc doesn't export it.)
static int parse_int64(const char *p, const char **end, long long *out)
{
    int neg = 0;
    if (*p == '+' || *p == '-')
        neg = *p++ == '-';
    if (*p < '0' || *p > '9')
        return -1;
    unsigned long long v = 0, limit = neg ? 9223372036854775808ull : 9223372036854775807ull;
    for (; *p >= '0' && *p <= '9'; p++) {
        unsigned d = (unsigned)(*p - '0');
        if (v > (limit - d) / 10)
            return -1;
        v = v * 10 + d;
    }
    *end = p;
    *out = neg ? (long long)(0 - v) : (long long)v;
    return 0;
}

static void ws(Cur *c)
{
    while (c->p < c->end && (*c->p == ' ' || *c->p == '\t' || *c->p == '\n' || *c->p == '\r'))
        c->p++;
}

static int peek(Cur *c)
{
    ws(c);
    return c->p < c->end ? (unsigned char)*c->p : -1;
}

// At an opening quote: moves past the closing quote. Sets s/e to the content.
static int scan_string(Cur *c, const char **s, const char **e)
{
    if (peek(c) != '"')
        return c->bad = 1, -1;
    const char *q = ++c->p;
    while (c->p < c->end && *c->p != '"') {
        if (*c->p == '\\')
            c->p++;
        c->p++;
    }
    if (c->p >= c->end)
        return c->bad = 1, -1;
    *s = q;
    *e = c->p++;
    return 0;
}

// Skips an array or object, from its opening bracket.
static int scan_compound(Cur *c)
{
    int depth = 0;
    while (c->p < c->end) {
        char ch = *c->p;
        if (ch == '"') {
            const char *s, *e;
            if (scan_string(c, &s, &e))
                return -1;
            continue;
        }
        c->p++;
        if (ch == '[' || ch == '{')
            depth++;
        else if ((ch == ']' || ch == '}') && --depth == 0)
            return 0;
    }
    return c->bad = 1, -1;
}

static int read_value(Cur *c, JV *v)
{
    memset(v, 0, sizeof(*v));
    int ch = peek(c);
    if (ch == '"') {
        v->t = JV_STRING;
        return scan_string(c, &v->s, &v->e);
    }
    if (ch == '[' || ch == '{') {
        v->t = ch == '[' ? JV_ARRAY : JV_OBJECT;
        v->s = c->p;
        int rc = scan_compound(c);
        v->e = c->p;
        return rc;
    }
    if (ch == 't' && c->end - c->p >= 4 && !memcmp(c->p, "true", 4)) {
        c->p += 4;
        v->t = JV_BOOL, v->l = 1;
        return 0;
    }
    if (ch == 'f' && c->end - c->p >= 5 && !memcmp(c->p, "false", 5)) {
        c->p += 5;
        v->t = JV_BOOL, v->l = 0;
        return 0;
    }
    if (ch == 'n' && c->end - c->p >= 4 && !memcmp(c->p, "null", 4)) {
        c->p += 4;
        v->t = JV_NULL;
        return 0;
    }
    // Number: integer syntax → long (if it fits), anything with . e E → double.
    char buf[64];
    size_t n = 0;
    int integer = 1;
    while (c->p < c->end && n < sizeof(buf) - 1 && strchr("+-0123456789.eE", *c->p)) {
        if (*c->p == '.' || *c->p == 'e' || *c->p == 'E')
            integer = 0;
        buf[n++] = *c->p++;
    }
    buf[n] = 0;
    if (n == 0)
        return c->bad = 1, -1;
    if (integer) {
        long long l;
        const char *end;
        if (parse_int64(buf, &end, &l) == 0 && *end == 0) {
            v->t = JV_LONG, v->l = l;
            return 0;
        }
    }
    v->t = JV_DOUBLE;
    v->d = strtod(buf, NULL);
    return 0;
}

static int skip_value(Cur *c)
{
    JV v;
    return read_value(c, &v);
}

// Object iteration: obj_begin at '{'; obj_next reads the next key (decoded only if plain ASCII without escapes, which
// every key we look for is) and leaves the cursor at its value. Returns 1 for a key, 0 at the end, -1 on error.
static int obj_begin(Cur *c) { return peek(c) == '{' ? (c->p++, 0) : (c->bad = 1, -1); }

static int obj_next(Cur *c, char *key, size_t cap, int *first)
{
    int ch = peek(c);
    if (ch == '}') {
        c->p++;
        return 0;
    }
    if (!*first) {
        if (ch != ',')
            return c->bad = 1, -1;
        c->p++;
    }
    *first = 0;
    const char *s, *e;
    if (scan_string(c, &s, &e))
        return -1;
    size_t n = (size_t)(e - s);
    if (n >= cap || memchr(s, '\\', n))
        n = 0; // too long or escaped: matches nothing we look for
    memcpy(key, s, n);
    key[n] = 0;
    if (peek(c) != ':')
        return c->bad = 1, -1;
    c->p++;
    return 1;
}

static int arr_begin(Cur *c) { return peek(c) == '[' ? (c->p++, 0) : (c->bad = 1, -1); }

static int arr_next(Cur *c, int *first)
{
    int ch = peek(c);
    if (ch == ']') {
        c->p++;
        return 0;
    }
    if (!*first) {
        if (ch != ',')
            return c->bad = 1, -1;
        c->p++;
    }
    *first = 0;
    return c->bad ? -1 : 1;
}

// Decodes a JSON string's content to UTF-8 (\uXXXX incl. surrogate pairs). Returns the length; out is NUL-terminated.
static size_t decode_string(const char *s, const char *e, char *out, size_t cap)
{
    size_t n = 0;
#define PUT(b) do { if (n + 1 < cap) out[n++] = (char)(b); } while (0)
    while (s < e) {
        unsigned char ch = (unsigned char)*s++;
        if (ch != '\\' || s >= e) {
            PUT(ch);
            continue;
        }
        char esc = *s++;
        switch (esc) {
        case 'n': PUT('\n'); break;
        case 't': PUT('\t'); break;
        case 'r': PUT('\r'); break;
        case 'b': PUT('\b'); break;
        case 'f': PUT('\f'); break;
        case 'u': {
            unsigned cp = 0;
            for (int i = 0; i < 4 && s < e; i++, s++)
                cp = cp * 16 + (unsigned)(*s <= '9' ? *s - '0' : (*s | 32) - 'a' + 10);
            if (cp >= 0xD800 && cp < 0xDC00 && e - s >= 6 && s[0] == '\\' && s[1] == 'u') {
                unsigned lo = 0;
                for (int i = 2; i < 6; i++)
                    lo = lo * 16 + (unsigned)(s[i] <= '9' ? s[i] - '0' : (s[i] | 32) - 'a' + 10);
                if (lo >= 0xDC00 && lo < 0xE000) {
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    s += 6;
                }
            }
            if (cp < 0x80) {
                PUT(cp);
            } else if (cp < 0x800) {
                PUT(0xC0 | (cp >> 6));
                PUT(0x80 | (cp & 0x3F));
            } else if (cp < 0x10000) {
                PUT(0xE0 | (cp >> 12));
                PUT(0x80 | ((cp >> 6) & 0x3F));
                PUT(0x80 | (cp & 0x3F));
            } else {
                PUT(0xF0 | (cp >> 18));
                PUT(0x80 | ((cp >> 12) & 0x3F));
                PUT(0x80 | ((cp >> 6) & 0x3F));
                PUT(0x80 | (cp & 0x3F));
            }
            break;
        }
        default: PUT(esc); break; // \" \\ \/
        }
    }
#undef PUT
    if (cap)
        out[n] = 0;
    return n;
}

// ---- PC value conversions: 0 ok, 1 absent, -1 error (PC throws: object's Chroma data dropped) ---------------------

static int cv_float(const JV *v, float *out)
{
    switch (v->t) {
    case JV_ABSENT: case JV_NULL: return 1;
    case JV_LONG: *out = (float)v->l; return 0;
    case JV_DOUBLE: *out = (float)v->d; return 0;
    default: return -1;
    }
}

static int cv_bool(const JV *v, uint8_t *out)
{
    switch (v->t) {
    case JV_ABSENT: case JV_NULL: return 1;
    case JV_BOOL: case JV_LONG: *out = v->l != 0; return 0;
    case JV_DOUBLE: *out = v->d != 0; return 0; // NaN != 0 too, as Convert.ToBoolean
    default: return -1;
    }
}

// Convert.ToInt32 of a long or double (doubles round half to even; out of range throws).
static int to_int32_num(const JV *v, int32_t *out)
{
    if (v->t == JV_LONG) {
        if (v->l < INT32_MIN || v->l > INT32_MAX)
            return -1;
        *out = (int32_t)v->l;
        return 0;
    }
    if (!(v->d >= -2147483648.5 && v->d < 2147483647.5))
        return -1;
    double r = nearbyint(v->d); // default rounding mode: to nearest, ties to even
    if (r > INT32_MAX || r < INT32_MIN)
        return -1;
    *out = (int32_t)r;
    return 0;
}

// Get<int?>: numbers convert, everything else fails the cast.
static int cv_int(const JV *v, int32_t *out)
{
    if (v->t == JV_ABSENT || v->t == JV_NULL)
        return 1;
    if (v->t != JV_LONG && v->t != JV_DOUBLE)
        return -1;
    return to_int32_num(v, out);
}

static int is_ws(char ch) { return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\v' || ch == '\f'; }

// Convert.ToInt32(object) for an array element: null 0, bool 0/1, numbers, strings parsed as integers.
static int to_int32_obj(const JV *v, int32_t *out)
{
    switch (v->t) {
    case JV_NULL: *out = 0; return 0;
    case JV_BOOL: *out = (int32_t)v->l; return 0;
    case JV_LONG: case JV_DOUBLE: return to_int32_num(v, out);
    case JV_STRING: {
        char buf[64];
        decode_string(v->s, v->e, buf, sizeof(buf));
        const char *p = buf, *end;
        long long l;
        while (is_ws(*p))
            p++;
        if (parse_int64(p, &end, &l) != 0)
            return -1;
        while (is_ws(*end))
            end++;
        if (*end || l < INT32_MIN || l > INT32_MAX)
            return -1;
        *out = (int32_t)l;
        return 0;
    }
    default: return -1;
    }
}

// Convert.ToSingle(object) for a color component.
static int to_single_obj(const JV *v, float *out)
{
    switch (v->t) {
    case JV_NULL: *out = 0; return 0;
    case JV_BOOL: *out = (float)v->l; return 0;
    case JV_LONG: *out = (float)v->l; return 0;
    case JV_DOUBLE: *out = (float)v->d; return 0;
    case JV_STRING: {
        char buf[64], *end;
        decode_string(v->s, v->e, buf, sizeof(buf));
        char *p = buf;
        while (is_ws(*p))
            p++;
        if (!*p)
            return -1;
        double d = strtod(p, &end);
        while (is_ws(*end))
            end++;
        if (*end || end == p)
            return -1;
        *out = (float)d;
        return 0;
    }
    default: return -1;
    }
}

// GetColor: an array of at least 3 components, alpha 1 if missing.
static int cv_color(const JV *v, ChColor *out)
{
    if (v->t == JV_ABSENT || v->t == JV_NULL)
        return 1;
    if (v->t != JV_ARRAY)
        return -1;
    Cur c = {v->s, v->e, 0};
    float comp[4] = {0, 0, 0, 1};
    int n = 0, first = 1, rc;
    arr_begin(&c);
    while ((rc = arr_next(&c, &first)) == 1) {
        JV e;
        if (read_value(&c, &e))
            return -1;
        float f;
        if (to_single_obj(&e, &f))
            return -1; // nested arrays/objects throw in Convert.ToSingle
        if (n < 4)
            comp[n] = f;
        n++;
    }
    if (rc < 0 || n < 3)
        return -1;
    out->r = comp[0], out->g = comp[1], out->b = comp[2], out->a = comp[3];
    return 0;
}

static const char *const k_easing_names[] = {CH_EASING_NAMES};
#define N_EASINGS ((int)(sizeof(k_easing_names) / sizeof(k_easing_names[0])))
static const char *const k_lerp_names[] = {"RGB", "HSV"};

// GetStringToEnum: must be a string; Enum.Parse (case-sensitive name, or a number; whitespace around is allowed).
static int cv_enum(const JV *v, const char *const *names, int n_names, int8_t *out)
{
    if (v->t == JV_ABSENT || v->t == JV_NULL)
        return 1;
    if (v->t != JV_STRING)
        return -1;
    char buf[64];
    decode_string(v->s, v->e, buf, sizeof(buf));
    char *p = buf, *q;
    while (is_ws(*p))
        p++;
    q = p + strlen(p);
    while (q > p && is_ws(q[-1]))
        *--q = 0;
    for (int i = 0; i < n_names; i++)
        if (!strcmp(p, names[i])) {
            *out = (int8_t)i;
            return 0;
        }
    if (*p == '-' || *p == '+' || (*p >= '0' && *p <= '9')) {
        char *end;
        long l = strtol(p, &end, 10);
        if (!*end && l >= -128 && l <= 127) {
            *out = (int8_t)l;
            return 0;
        }
    }
    return -1;
}

// ---- growable tables -----------------------------------------------------------------------------------------------

static chroma_realloc_fn g_realloc = realloc;
static chroma_free_fn g_free = free;

void chroma_set_allocator(chroma_realloc_fn realloc_fn, chroma_free_fn free_fn)
{
    g_realloc = realloc_fn ? realloc_fn : realloc;
    g_free = free_fn ? free_fn : free;
}

static int grow(void **arr, int *cap, int need, size_t size)
{
    if (need <= *cap)
        return 0;
    int c = *cap ? *cap : 256;
    while (c < need)
        c *= 2;
    void *p = g_realloc(*arr, (size_t)c * size);
    if (!p)
        return -1;
    *arr = p;
    *cap = c;
    return 0;
}

typedef struct Reader {
    ChMap *m;
    int cap_obj[CH_KINDS], cap_events, cap_odata, cap_edata, cap_ids, cap_strings;
    int v2;      // v2 key names
    int oom;
    int32_t *edata_hash; // open addressing over edata indices (-1 empty), for storing identical entries once
    int hash_cap;
} Reader;

static ChObject *add_object(Reader *r, ChKind k)
{
    ChMap *m = r->m;
    if (grow((void **)&m->obj[k], &r->cap_obj[k], m->n_obj[k] + 1, sizeof(ChObject)))
        return r->oom = 1, NULL;
    ChObject *o = &m->obj[k][m->n_obj[k]++];
    memset(o, 0, sizeof(*o));
    o->data = CH_DATA_NONE;
    return o;
}

static int add_ids(Reader *r, const int32_t *ids, int n)
{
    ChMap *m = r->m;
    if (grow((void **)&m->ids, &r->cap_ids, m->n_ids + n, sizeof(int32_t)))
        return r->oom = 1, -1;
    memcpy(m->ids + m->n_ids, ids, (size_t)n * sizeof(int32_t));
    int off = m->n_ids;
    m->n_ids += n;
    return off;
}

static int add_string(Reader *r, const char *s, size_t n)
{
    ChMap *m = r->m;
    if (grow((void **)&m->strings, &r->cap_strings, m->n_strings + (int)n + 1, 1))
        return r->oom = 1, -1;
    memcpy(m->strings + m->n_strings, s, n);
    m->strings[m->n_strings + n] = 0;
    int off = m->n_strings;
    m->n_strings += (int)n + 1;
    return off;
}

// ---- customData ----------------------------------------------------------------------------------------------------

// Reads the values of `keys` from a customData object (last occurrence wins, as a dictionary). A value that isn't an
// object (customData: 5) gives CustomJSONData nothing to read; treat as empty.
static void read_keys(const JV *obj, const char *const *keys, int n, JV *vals)
{
    for (int i = 0; i < n; i++)
        vals[i].t = JV_ABSENT;
    if (obj->t != JV_OBJECT)
        return;
    Cur c = {obj->s, obj->e, 0};
    char key[32];
    int first = 1;
    obj_begin(&c);
    while (obj_next(&c, key, sizeof(key), &first) == 1) {
        int i;
        for (i = 0; i < n; i++)
            if (!strcmp(key, keys[i]))
                break;
        if (i < n)
            read_value(&c, &vals[i]);
        else
            skip_value(&c);
        if (c.bad)
            return;
    }
}

// Notes, bombs, arcs, chains (ChromaNoteData) and walls (ChromaObjectData).
static int32_t object_data(Reader *r, const JV *custom, int note_like)
{
    enum { K_COLOR, K_SPAWN, K_DISABLE_SPAWN, K_DEBRIS, K_N };
    const char *keys[K_N] = {r->v2 ? "_color" : "color", "spawnEffect", "_disableSpawnEffect", "disableDebris"};
    JV v[K_N];
    read_keys(custom, keys, note_like ? K_N : 1, v);
    ChObjectData d;
    memset(&d, 0, sizeof(d));
    d.spawn_effect = d.disable_debris = -1;
    int rc = cv_color(&v[K_COLOR], &d.color);
    if (rc < 0)
        return CH_DATA_ERROR;
    d.has_color = rc == 0;
    if (note_like) {
        uint8_t b;
        // spawnEffect ?? !_disableSpawnEffect (the second is only read when the first is absent)
        rc = cv_bool(&v[K_SPAWN], &b);
        if (rc < 0)
            return CH_DATA_ERROR;
        if (rc == 0) {
            d.spawn_effect = (int8_t)b;
        } else {
            rc = cv_bool(&v[K_DISABLE_SPAWN], &b);
            if (rc < 0)
                return CH_DATA_ERROR;
            if (rc == 0)
                d.spawn_effect = (int8_t)!b;
        }
        rc = cv_bool(&v[K_DEBRIS], &b);
        if (rc < 0)
            return CH_DATA_ERROR;
        if (rc == 0)
            d.disable_debris = (int8_t)b;
    }
    if (!d.has_color && d.spawn_effect < 0 && d.disable_debris < 0)
        return CH_DATA_NONE;
    ChMap *m = r->m;
    if (grow((void **)&m->odata, &r->cap_odata, m->n_odata + 1, sizeof(ChObjectData)))
        return r->oom = 1, CH_DATA_NONE;
    m->odata[m->n_odata] = d;
    return m->n_odata++;
}

// An integer array (lightID / propID): each element through Convert.ToInt32. Returns 0, or -1 if one fails.
static int read_id_array(Reader *r, const JV *v, int32_t *off, int32_t *n)
{
    int32_t ids[256];
    int count = 0, first = 1, rc, failed = 0;
    Cur c = {v->s, v->e, 0};
    *off = r->m->n_ids;
    *n = 0;
    arr_begin(&c);
    while ((rc = arr_next(&c, &first)) == 1) {
        JV e;
        int32_t id;
        if (read_value(&c, &e))
            return -1;
        if (to_int32_obj(&e, &id)) {
            failed = 1;
            continue;
        }
        ids[count++] = id;
        if (count == 256) {
            if (add_ids(r, ids, count) < 0)
                return -1;
            *n += count;
            count = 0;
        }
    }
    if (count && add_ids(r, ids, count) < 0)
        return -1;
    *n += count;
    return rc < 0 || failed ? -1 : 0;
}

enum {
    E_COLOR, E_PROPID, E_EASING, E_LERP, E_LOCK, E_NAME, E_DIRECTION, E_COUNTER_SPIN, E_RESET, E_STEP, E_PROP, E_SPEED,
    E_PRECISE_SPEED, E_ROTATION, E_STEP_MULT, E_PROP_MULT, E_SPEED_MULT, E_GRADIENT, E_LIGHTID, E_N
};
static const char *const k_event_keys_v2[E_N] = {
    "_color", "_propID", "_easing", "_lerpType", "_lockPosition", "_nameFilter", "_direction", "_counterSpin",
    "_reset", "_step", "_prop", "_speed", "_preciseSpeed", "_rotation", "_stepMult", "_propMult", "_speedMult",
    "_lightGradient", "_lightID"};
// v3: "\x01" stands for the v2-only keys; no JSON key is "\x01" (obj_next only returns unescaped keys), so they stay
// absent.
static const char *const k_event_keys_v3[E_N] = {
    "color", "\x01", "easing", "lerpType", "lockRotation", "nameFilter", "direction", "\x01", "\x01", "step", "prop",
    "speed", "\x01", "rotation", "\x01", "\x01", "\x01", "\x01", "lightID"};

// ChromaEventData's constructor. Fills *d and returns 0, or -1 (error: no entry).
static int event_data(Reader *r, const JV *custom, ChEventData *d)
{
    JV v[E_N];
    read_keys(custom, r->v2 ? k_event_keys_v2 : k_event_keys_v3, E_N, v);
    memset(d, 0, sizeof(*d));
    d->step_mult = d->prop_mult = d->speed_mult = 1;
    d->easing = d->lerp = -1;
    int rc;

    if ((rc = cv_color(&v[E_COLOR], &d->color)) < 0)
        return -1;
    if (rc == 0)
        d->has |= CH_E_COLOR;

    // propID (v2): kept as the raw object; PC converts it only when the event plays.
    if (r->v2 && v[E_PROPID].t == JV_ARRAY) {
        d->has |= CH_E_PROPID;
        d->propid_list = 1;
        if (read_id_array(r, &v[E_PROPID], &d->propid_off, &d->propid_n))
            d->propid_bad = 1;
    } else if (r->v2 && v[E_PROPID].t == JV_LONG) {
        int32_t id = (int32_t)v[E_PROPID].l; // (int)long: unchecked
        d->has |= CH_E_PROPID;
        d->propid_off = add_ids(r, &id, 1);
        d->propid_n = 1;
    }

    if ((rc = cv_enum(&v[E_EASING], k_easing_names, N_EASINGS, &d->easing)) < 0)
        return -1;
    if (rc == 0)
        d->has |= CH_E_EASING;
    if ((rc = cv_enum(&v[E_LERP], k_lerp_names, 2, &d->lerp)) < 0)
        return -1;
    if (rc == 0)
        d->has |= CH_E_LERP;
    if (cv_bool(&v[E_LOCK], &d->lock_position) < 0)
        return -1;

    // nameFilter: Get<string>. Numbers become their text; other non-strings fail the cast.
    const JV *nf = &v[E_NAME];
    if (nf->t == JV_STRING) {
        char buf[256];
        size_t n = decode_string(nf->s, nf->e, buf, sizeof(buf));
        d->name_off = add_string(r, buf, n);
        d->has |= CH_E_NAME;
    } else if (nf->t == JV_LONG || nf->t == JV_DOUBLE) {
        char buf[64];
        if (nf->t == JV_LONG) {
            snprintf(buf, sizeof(buf), "%lld", (long long)nf->l);
        } else {
            // double.ToString(): the shortest text that reads back to the same double (exponent forms are rare
            // here and may differ in spelling).
            for (int prec = 1; prec <= 17; prec++) {
                snprintf(buf, sizeof(buf), "%.*g", prec, nf->d);
                if (strtod(buf, NULL) == nf->d)
                    break;
            }
        }
        d->name_off = add_string(r, buf, strlen(buf));
        d->has |= CH_E_NAME;
    } else if (nf->t != JV_ABSENT && nf->t != JV_NULL) {
        return -1;
    }

    if ((rc = cv_int(&v[E_DIRECTION], &d->direction)) < 0)
        return -1;
    if (rc == 0)
        d->has |= CH_E_DIRECTION;
    if (r->v2) {
        if ((rc = cv_bool(&v[E_COUNTER_SPIN], &d->counter_spin)) < 0)
            return -1;
        if (rc == 0)
            d->has |= CH_E_COUNTER_SPIN;
        if ((rc = cv_bool(&v[E_RESET], &d->reset)) < 0)
            return -1;
        if (rc == 0)
            d->has |= CH_E_RESET;
    }
    if ((rc = cv_float(&v[E_STEP], &d->step)) < 0)
        return -1;
    if (rc == 0)
        d->has |= CH_E_STEP;
    if ((rc = cv_float(&v[E_PROP], &d->prop)) < 0)
        return -1;
    if (rc == 0)
        d->has |= CH_E_PROP;
    // speed ?? (v2 ? _preciseSpeed : null)
    if ((rc = cv_float(&v[E_SPEED], &d->speed)) < 0)
        return -1;
    if (rc == 1 && r->v2 && (rc = cv_float(&v[E_PRECISE_SPEED], &d->speed)) < 0)
        return -1;
    if (rc == 0)
        d->has |= CH_E_SPEED;
    if ((rc = cv_float(&v[E_ROTATION], &d->rotation)) < 0)
        return -1;
    if (rc == 0)
        d->has |= CH_E_ROTATION;
    if (r->v2) {
        if (cv_float(&v[E_STEP_MULT], &d->step_mult) < 0 || cv_float(&v[E_PROP_MULT], &d->prop_mult) < 0 ||
            cv_float(&v[E_SPEED_MULT], &d->speed_mult) < 0)
            return -1;

        // _lightGradient: Get<CustomData> (must be an object), then _duration (float, default 0), _startColor and
        // _endColor (default white), _easing (default easeLinear).
        const JV *g = &v[E_GRADIENT];
        if (g->t != JV_ABSENT && g->t != JV_NULL) {
            if (g->t != JV_OBJECT)
                return -1;
            static const char *const gkeys[4] = {"_duration", "_startColor", "_endColor", "_easing"};
            JV gv[4];
            read_keys(g, gkeys, 4, gv);
            d->grad_duration = 0;
            d->grad_start = d->grad_end = (ChColor){1, 1, 1, 1};
            d->grad_easing = 0;
            if (cv_float(&gv[0], &d->grad_duration) < 0 || cv_color(&gv[1], &d->grad_start) < 0 ||
                cv_color(&gv[2], &d->grad_end) < 0 || cv_enum(&gv[3], k_easing_names, N_EASINGS, &d->grad_easing) < 0)
                return -1;
            d->has |= CH_E_GRADIENT;
        }
    }

    // lightID: Get<object>: an array (each Convert.ToInt32, which can throw), an integer, else ignored.
    const JV *l = &v[E_LIGHTID];
    if (l->t == JV_ARRAY) {
        if (read_id_array(r, l, &d->lightid_off, &d->lightid_n))
            return -1;
        d->has |= CH_E_LIGHTID;
    } else if (l->t == JV_LONG) {
        int32_t id = (int32_t)l->l;
        d->lightid_off = add_ids(r, &id, 1);
        d->lightid_n = 1;
        d->has |= CH_E_LIGHTID;
    }
    return 0;
}

static uint32_t edata_hash(const ChEventData *d)
{
    const unsigned char *p = (const unsigned char *)d;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < sizeof(*d); i++)
        h = (h ^ p[i]) * 16777619u;
    return h;
}

// Stores *d (built with memset first, so padding compares equal) and returns its index; an identical entry is reused.
static int32_t store_event_data(Reader *r, const ChEventData *d)
{
    ChMap *m = r->m;
    if ((m->n_edata + 1) * 2 > r->hash_cap) {
        int cap = r->hash_cap ? r->hash_cap * 2 : 1024;
        int32_t *t = g_realloc(NULL, (size_t)cap * sizeof(int32_t));
        if (!t)
            return r->oom = 1, CH_DATA_NONE;
        memset(t, 0xFF, (size_t)cap * sizeof(int32_t));
        for (int i = 0; i < m->n_edata; i++) {
            uint32_t j = edata_hash(&m->edata[i]) & (uint32_t)(cap - 1);
            while (t[j] >= 0)
                j = (j + 1) & (uint32_t)(cap - 1);
            t[j] = i;
        }
        if (r->edata_hash)
            g_free(r->edata_hash);
        r->edata_hash = t, r->hash_cap = cap;
    }
    uint32_t j = edata_hash(d) & (uint32_t)(r->hash_cap - 1);
    for (; r->edata_hash[j] >= 0; j = (j + 1) & (uint32_t)(r->hash_cap - 1))
        if (!memcmp(&m->edata[r->edata_hash[j]], d, sizeof(*d)))
            return r->edata_hash[j];
    if (grow((void **)&m->edata, &r->cap_edata, m->n_edata + 1, sizeof(ChEventData)))
        return r->oom = 1, CH_DATA_NONE;
    memcpy(&m->edata[m->n_edata], d, sizeof(*d));
    r->edata_hash[j] = m->n_edata;
    return m->n_edata++;
}

static int event_data_is_empty(const ChEventData *d)
{
    return d->has == 0 && !d->lock_position && d->step_mult == 1 && d->prop_mult == 1 && d->speed_mult == 1;
}

// ---- beatmap objects -----------------------------------------------------------------------------------------------

#define MAX_FIELDS 12

// Reads one array element: numeric fields named in `names` (0 if missing or not a number) and the customData object.
static void read_element(Cur *c, const char *const *names, int n, double *vals, JV *custom, const char *custom_key)
{
    for (int i = 0; i < n; i++)
        vals[i] = 0;
    custom->t = JV_ABSENT;
    if (peek(c) != '{') {
        skip_value(c);
        return;
    }
    char key[32];
    int first = 1;
    obj_begin(c);
    while (obj_next(c, key, sizeof(key), &first) == 1) {
        if (!strcmp(key, custom_key)) {
            read_value(c, custom);
            continue;
        }
        int i;
        for (i = 0; i < n; i++)
            if (!strcmp(key, names[i]))
                break;
        JV v;
        read_value(c, &v);
        if (i < n)
            vals[i] = v.t == JV_LONG ? (double)v.l : v.t == JV_DOUBLE ? v.d : 0;
        if (c->bad)
            return;
    }
}

// Reads every element of the array at the cursor with read_element and hands it to `fn`.
typedef void (*ElementFn)(Reader *r, const double *vals, const JV *custom, void *ctx);

// A root key that appears twice replaces the first (a dictionary, as JSON.parse and Newtonsoft read it; seen in a
// v3 file with "bombNotes" and "obstacles" repeated as []). Drops what the kind's earlier array added.
static void reset_kind(Reader *r, int kind)
{
    ChMap *m = r->m;
    if (kind < CH_KINDS) {
        for (int i = 0; i < m->n_obj[kind]; i++)
            m->errors -= m->obj[kind][i].data == CH_DATA_ERROR;
        m->n_obj[kind] = 0;
    } else {
        for (int i = 0; i < m->n_events; i++)
            m->errors -= m->events[i].data == CH_DATA_ERROR;
        m->n_events = 0;
    }
}

static void read_array(Reader *r, Cur *c, const char *const *names, int n, const char *custom_key, ElementFn fn,
                       void *ctx)
{
    double vals[MAX_FIELDS];
    JV custom;
    int first = 1;
    if (peek(c) != '[') {
        skip_value(c);
        return;
    }
    arr_begin(c);
    while (arr_next(c, &first) == 1 && !r->oom) {
        read_element(c, names, n, vals, &custom, custom_key);
        if (c->bad)
            return;
        fn(r, vals, &custom, ctx);
    }
}

static void put_object(Reader *r, ChKind k, const double *f, const JV *custom)
{
    // f: beat, beat2, x, y, c, d, tx, ty
    ChObject *o = add_object(r, k);
    if (!o)
        return;
    o->beat = (float)f[0];
    o->beat2 = (float)f[1];
    o->x = (int32_t)f[2], o->y = (int32_t)f[3], o->c = (int32_t)f[4], o->d = (int32_t)f[5];
    o->tx = (int32_t)f[6], o->ty = (int32_t)f[7];
    o->data = object_data(r, custom, k != CH_WALL);
    if (o->data == CH_DATA_ERROR)
        r->m->errors++;
}

static void put_event(Reader *r, double beat, double type, double value, double fvalue, const JV *custom)
{
    ChMap *m = r->m;
    if (grow((void **)&m->events, &r->cap_events, m->n_events + 1, sizeof(ChEvent)))
        return (void)(r->oom = 1);
    ChEvent *e = &m->events[m->n_events++];
    e->beat = (float)beat;
    e->type = (int32_t)type;
    e->value = (int32_t)value;
    e->fvalue = (float)fvalue;
    ChEventData d;
    if (event_data(r, custom, &d) < 0) {
        e->data = CH_DATA_ERROR;
        m->errors++;
    } else {
        e->data = event_data_is_empty(&d) ? CH_DATA_NONE : store_event_data(r, &d);
    }
}

// v2
static const char *const k_v2_note[] = {"_time", "_lineIndex", "_lineLayer", "_type", "_cutDirection"};
static void v2_note(Reader *r, const double *v, const JV *custom, void *ctx)
{
    int type = (int)v[3];
    if (type == 0 || type == 1) {
        double f[8] = {v[0], 0, v[1], v[2], type, v[4], 0, 0};
        put_object(r, CH_NOTE, f, custom);
    } else if (type == 3) {
        double f[8] = {v[0], 0, v[1], v[2], 0, 0, 0, 0};
        put_object(r, CH_BOMB, f, custom);
    } else {
        r->m->dropped_notes++;
    }
}

static const char *const k_v2_wall[] = {"_time", "_lineIndex", "_type", "_duration", "_width"};
static void v2_wall(Reader *r, const double *v, const JV *custom, void *ctx)
{
    int high = (int)v[2] == 1; // the game: _type 1 → layer 2, height 3; anything else → layer 0, height 5
    double f[8] = {v[0], v[3], v[1], high ? 2 : 0, v[4], high ? 3 : 5, 0, 0};
    put_object(r, CH_WALL, f, custom);
}

static const char *const k_v2_arc[] = {"_headTime", "_tailTime", "_headLineIndex", "_headLineLayer", "_colorType",
                                       "_headCutDirection", "_tailLineIndex", "_tailLineLayer"};
static void v2_arc(Reader *r, const double *v, const JV *custom, void *ctx) { put_object(r, CH_ARC, v, custom); }

static const char *const k_v2_event[] = {"_time", "_type", "_value", "_floatValue"};
static void v2_event(Reader *r, const double *v, const JV *custom, void *ctx)
{
    put_event(r, v[0], v[1], v[2], v[3], custom);
}

// v3
static const char *const k_v3_note[] = {"b", "\x01", "x", "y", "c", "d"};
static void v3_note(Reader *r, const double *v, const JV *custom, void *ctx)
{
    double f[8] = {v[0], 0, v[2], v[3], v[4], v[5], 0, 0};
    put_object(r, CH_NOTE, f, custom);
}

static const char *const k_v3_bomb[] = {"b", "x", "y"};
static void v3_bomb(Reader *r, const double *v, const JV *custom, void *ctx)
{
    double f[8] = {v[0], 0, v[1], v[2], 0, 0, 0, 0};
    put_object(r, CH_BOMB, f, custom);
}

static const char *const k_v3_wall[] = {"b", "d", "x", "y", "w", "h"};
static void v3_wall(Reader *r, const double *v, const JV *custom, void *ctx)
{
    double f[8] = {v[0], v[1], v[2], v[3], v[4], v[5], 0, 0};
    put_object(r, CH_WALL, f, custom);
}

static const char *const k_v3_slider[] = {"b", "tb", "x", "y", "c", "d", "tx", "ty"};
static void v3_arc(Reader *r, const double *v, const JV *custom, void *ctx) { put_object(r, CH_ARC, v, custom); }
static void v3_chain(Reader *r, const double *v, const JV *custom, void *ctx) { put_object(r, CH_CHAIN, v, custom); }

static const char *const k_v3_event[] = {"b", "et", "i", "f"};
static void v3_event(Reader *r, const double *v, const JV *custom, void *ctx)
{
    put_event(r, v[0], v[1], v[2], v[3], custom);
}

#define N(a) ((int)(sizeof(a) / sizeof(a[0])))

// ---- legacy Chroma 1 RGB events (v2) -------------------------------------------------------------------------------

// LegacyLightHelper: per event type, the RGB events (value >= 2000000000) of the game's basic events; an event without
// a color takes the last RGB color whose time is <= its own. Types 5 (boost) and 100 (BPM) aren't basic events.
typedef struct Legacy {
    int32_t type;
    float beat;
    int32_t index; // file index
} Legacy;

static int cmp_legacy(const void *a, const void *b)
{
    const Legacy *x = a, *y = b;
    if (x->type != y->type)
        return x->type < y->type ? -1 : 1;
    if (x->beat != y->beat)
        return x->beat < y->beat ? -1 : 1;
    return x->index < y->index ? -1 : x->index > y->index;
}

static void apply_legacy(Reader *r)
{
    ChMap *m = r->m;
    int n = 0;
    for (int i = 0; i < m->n_events; i++)
        n += m->events[i].value >= 2000000000 && m->events[i].type != 5 && m->events[i].type != 100;
    if (!n)
        return;
    Legacy *list = g_realloc(NULL, (size_t)n * sizeof(Legacy));
    if (!list)
        return (void)(r->oom = 1);
    n = 0;
    for (int i = 0; i < m->n_events; i++) {
        const ChEvent *e = &m->events[i];
        if (e->value >= 2000000000 && e->type != 5 && e->type != 100)
            list[n++] = (Legacy){e->type, e->beat, i};
    }
    // The game's list is sorted by time (stable for sorted files), so "the last RGB event with time <= t" is the one
    // with the latest beat <= t, and among equal beats the last in file order: the last entry <= (type, t, ∞).
    qsort(list, (size_t)n, sizeof(Legacy), cmp_legacy);
    for (int i = 0; i < m->n_events && !r->oom; i++) {
        ChEvent *e = &m->events[i];
        if (e->data == CH_DATA_ERROR || e->type == 5 || e->type == 100)
            continue;
        if (e->data >= 0 && (m->edata[e->data].has & CH_E_COLOR))
            continue;
        int lo = 0, hi = n; // first entry > (type, beat)
        while (lo < hi) {
            int mid = (lo + hi) / 2;
            if (list[mid].type < e->type || (list[mid].type == e->type && list[mid].beat <= e->beat))
                lo = mid + 1;
            else
                hi = mid;
        }
        if (lo == 0 || list[lo - 1].type != e->type)
            continue;
        int rgb = m->events[list[lo - 1].index].value - 2000000000;
        ChColor c = {((rgb >> 16) & 255) / 255.0f, ((rgb >> 8) & 255) / 255.0f, (rgb & 255) / 255.0f, 1};
        // edata entries are shared: change a copy.
        ChEventData d;
        if (e->data < 0) {
            memset(&d, 0, sizeof(d));
            d.step_mult = d.prop_mult = d.speed_mult = 1;
            d.easing = d.lerp = -1;
        } else {
            memcpy(&d, &m->edata[e->data], sizeof(d));
        }
        d.color = c;
        d.has |= CH_E_COLOR | CH_E_LEGACY;
        int32_t idx = store_event_data(r, &d);
        if (idx < 0)
            break;
        e->data = idx;
        m->legacy++;
    }
    g_free(list);
}

// ---- file ----------------------------------------------------------------------------------------------------------

static void free_table(void *p)
{
    if (p)
        g_free(p);
}

void chroma_free(ChMap *m)
{
    for (int k = 0; k < CH_KINDS; k++)
        free_table(m->obj[k]);
    free_table(m->events);
    free_table(m->odata);
    free_table(m->edata);
    free_table(m->ids);
    free_table(m->strings);
    memset(m, 0, sizeof(*m));
}

static void parse_version(const JV *v, ChMap *m)
{
    char buf[32];
    if (v->t != JV_STRING)
        return;
    decode_string(v->s, v->e, buf, sizeof(buf));
    int major = 0, minor = 0;
    if (sscanf(buf, "%d.%d", &major, &minor) >= 1) {
        m->version_major = major;
        m->version_minor = minor;
    }
}

int chroma_read(const char *text, size_t len, ChMap *m, char *err, size_t errcap)
{
    memset(m, 0, sizeof(*m));
    Reader r;
    memset(&r, 0, sizeof(r));
    r.m = m;
    if (len >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF)
        text += 3, len -= 3;

    // First pass over the root keys: the version decides the key names. Only the root's direct members are read.
    Cur c = {text, text + len, 0};
    char key[32];
    int first = 1;
    if (obj_begin(&c)) {
        snprintf(err, errcap, "not a JSON object");
        return -1;
    }
    JV v2ver = {0}, v3ver = {0};
    while (obj_next(&c, key, sizeof(key), &first) == 1) {
        if (!strcmp(key, "_version"))
            read_value(&c, &v2ver);
        else if (!strcmp(key, "version"))
            read_value(&c, &v3ver);
        else
            skip_value(&c);
        if (c.bad)
            break;
    }
    if (c.bad) {
        snprintf(err, errcap, "bad JSON near byte %ld", (long)(c.p - text));
        return -1;
    }
    if (v3ver.t == JV_STRING) {
        parse_version(&v3ver, m);
    } else {
        m->version_major = 2; // _version, or none: the game treats a missing version as v2 before 2.5
        parse_version(&v2ver, m);
    }
    if (m->version_major >= 4)
        return 0; // PC Chroma reads nothing from v4 beatmaps
    if (m->version_major < 2 || m->version_major > 3) {
        snprintf(err, errcap, "unknown version %d.%d", m->version_major, m->version_minor);
        return -1;
    }
    r.v2 = m->version_major == 2;

    c.p = text;
    first = 1;
    obj_begin(&c);
    while (obj_next(&c, key, sizeof(key), &first) == 1 && !r.oom) {
        if (r.v2 && !strcmp(key, "_notes")) {
            reset_kind(&r, CH_NOTE), reset_kind(&r, CH_BOMB), m->dropped_notes = 0;
            read_array(&r, &c, k_v2_note, N(k_v2_note), "_customData", v2_note, NULL);
        } else if (r.v2 && !strcmp(key, "_obstacles")) {
            reset_kind(&r, CH_WALL);
            read_array(&r, &c, k_v2_wall, N(k_v2_wall), "_customData", v2_wall, NULL);
        } else if (r.v2 && !strcmp(key, "_sliders")) {
            reset_kind(&r, CH_ARC);
            read_array(&r, &c, k_v2_arc, N(k_v2_arc), "_customData", v2_arc, NULL);
        } else if (r.v2 && !strcmp(key, "_events")) {
            reset_kind(&r, CH_KINDS);
            read_array(&r, &c, k_v2_event, N(k_v2_event), "_customData", v2_event, NULL);
        } else if (!r.v2 && !strcmp(key, "colorNotes")) {
            reset_kind(&r, CH_NOTE);
            read_array(&r, &c, k_v3_note, N(k_v3_note), "customData", v3_note, NULL);
        } else if (!r.v2 && !strcmp(key, "bombNotes")) {
            reset_kind(&r, CH_BOMB);
            read_array(&r, &c, k_v3_bomb, N(k_v3_bomb), "customData", v3_bomb, NULL);
        } else if (!r.v2 && !strcmp(key, "obstacles")) {
            reset_kind(&r, CH_WALL);
            read_array(&r, &c, k_v3_wall, N(k_v3_wall), "customData", v3_wall, NULL);
        } else if (!r.v2 && !strcmp(key, "sliders")) {
            reset_kind(&r, CH_ARC);
            read_array(&r, &c, k_v3_slider, N(k_v3_slider), "customData", v3_arc, NULL);
        } else if (!r.v2 && !strcmp(key, "burstSliders")) {
            reset_kind(&r, CH_CHAIN);
            read_array(&r, &c, k_v3_slider, N(k_v3_slider), "customData", v3_chain, NULL);
        } else if (!r.v2 && !strcmp(key, "basicBeatmapEvents")) {
            reset_kind(&r, CH_KINDS);
            read_array(&r, &c, k_v3_event, N(k_v3_event), "customData", v3_event, NULL);
        } else {
            skip_value(&c);
        }
        if (c.bad)
            break;
    }
    if (r.v2 && !c.bad && !r.oom)
        apply_legacy(&r);
    free_table(r.edata_hash);
    if (c.bad || r.oom) {
        snprintf(err, errcap, r.oom ? "out of memory" : "bad JSON near byte %ld", (long)(c.p - text));
        chroma_free(m);
        return -1;
    }
    return 0;
}
