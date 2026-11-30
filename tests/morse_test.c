/* SPDX-License-Identifier: GPL-3.0-or-later */
/* morse.c and learn.c on the computer: the code table, timing, player, keyer, decoder and flash cards.
 *   just morse-unit */
#include <stdio.h>
#include <string.h>
#include "../morse.c"
#include "../learn.c"
#include "../content.c"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static uint32_t rng = 12345u;
static uint32_t rnd(void) { return ln_rand(&rng); }

/* ------------------------------------------------------------------- table --- */
static void test_table(void)
{
    static const char ALL[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.,?'!/()&:;=+-_\"$@";
    char pat[8];
    uint32_t i;
    for (i = 0; ALL[i]; i++) {
        uint8_t c = mo_code(ALL[i]);
        CHECK(c > 1u, "code for %c", ALL[i]);
        CHECK(mo_char(c) == ALL[i], "round trip %c", ALL[i]);
    }
    CHECK(mo_code('a') == mo_code('A'), "lower case");
    CHECK(mo_code('#') == 0, "no code for #");
    CHECK(mo_char(0) == 0 && mo_char(1) == 0, "no character for 0 / 1");
    mo_pattern(mo_code('A'), pat);
    CHECK(!strcmp(pat, ".-"), "A is .- (%s)", pat);
    mo_pattern(mo_code('0'), pat);
    CHECK(!strcmp(pat, "-----"), "0 is ----- (%s)", pat);
    mo_pattern(mo_code('$'), pat);
    CHECK(!strcmp(pat, "...-..-"), "$ has 7 elements (%s)", pat);
    CHECK(mo_len(mo_code('E')) == 1 && mo_units(mo_code('E')) == 1, "E: one unit");
    CHECK(mo_units(mo_code('P')) == 11, "P: .--. is 11 units");
    /* PARIS: the characters' units, 4 gaps of 3 between them, a word gap of 7 */
    CHECK(mo_units(mo_code('P')) + mo_units(mo_code('A')) + mo_units(mo_code('R')) + mo_units(mo_code('I'))
              + mo_units(mo_code('S')) + 4 * 3 + 7 == 50, "PARIS is 50 units");
}

/* ------------------------------------------------------------------ timing --- */
static uint32_t play_ms(const char *text, uint32_t wpm, uint32_t eff)
{
    mo_player_t p;
    uint32_t t = 0;
    mo_player_init(&p, mo_dit_ms(wpm), mo_gap_ms(wpm, eff));
    while (*text)
        mo_player_push(&p, *text++);
    while (mo_player_busy(&p)) {
        mo_player_tick(&p);
        t++;
    }
    return t;
}

static void test_timing(void)
{
    uint32_t t;
    CHECK(mo_dit_ms(20) == 60, "20 WPM: 60 ms dit");
    CHECK(mo_dit_ms(5) == 240, "5 WPM: 240 ms dit");
    CHECK(mo_gap_ms(20, 20) == 60 && mo_gap_ms(20, 0) == 60 && mo_gap_ms(20, 25) == 60, "no Farnsworth: gap = dit");
    CHECK(mo_gap_ms(20, 10) == 217, "20/10 WPM gap unit 217 (%u)", mo_gap_ms(20, 10));
    t = play_ms("PARIS ", 20, 20);
    CHECK(t == 3000, "PARIS at 20 WPM takes 3 s (%u)", t);
    t = play_ms("PARIS ", 20, 10);
    CHECK(t > 5900 && t <= 6000, "PARIS at 20/10 WPM takes about 6 s (%u)", t);
    t = play_ms("E", 10, 10);
    CHECK(t == 120 + 3 * 120, "E then the character gap (%u)", t);
    t = play_ms("#E", 20, 20);
    CHECK(t == 60 + 180, "unknown characters skipped (%u)", t);
    /* a prosign: S and K run together (...-.- = 15 units), then the character gap */
    t = play_ms("<SK>", 20, 20);
    CHECK(t == (15 + 3) * 60, "<SK> is one sign (%u)", t);
    t = play_ms("<SK>", 20, 10);
    CHECK(t == 15 * 60 + 3 * 217, "<SK> at 20/10: its inside unstretched (%u)", t);
}

static void test_player_queue(void)
{
    mo_player_t p;
    uint32_t i, n = 0;
    mo_player_init(&p, 10, 10);
    for (i = 0; i < MO_PLAY_Q + 5u; i++)
        n += mo_player_push(&p, 'E') == 0;
    CHECK(n == MO_PLAY_Q - 1u, "queue holds %u", n);
    mo_player_tick(&p);
    CHECK(p.cur == 'E' && p.started, "cur and started");
    mo_player_stop(&p);
    CHECK(!mo_player_busy(&p) && mo_player_tick(&p) == 0, "stopped");
}

/* -------------------------------------------------------- player -> decoder --- */
/* the player's key-down / key-up, each run stretched by up to +-jitter %, into the decoder */
static void decode_run(const char *text, uint32_t wpm, uint32_t eff, uint32_t dec_wpm, uint32_t jitter, char *out)
{
    mo_player_t p;
    mo_dec_t d;
    uint32_t n = 0, run = 0, len;
    int last = 0, k;
    char c[2];
    mo_player_init(&p, mo_dit_ms(wpm), mo_gap_ms(wpm, eff));
    mo_dec_init(&d, mo_dit_ms(dec_wpm), mo_gap_ms(dec_wpm, eff == wpm ? dec_wpm : eff));
    while (*text)
        mo_player_push(&p, *text++);
    mo_player_push(&p, ' ');
    for (;;) {
        int busy = mo_player_busy(&p);
        k = busy ? mo_player_tick(&p) : 0;
        if (k == last && busy) {
            run++;
            continue;
        }
        len = run;
        if (jitter)
            len = (uint32_t)((int32_t)len + (int32_t)len * ((int32_t)(rnd() % (2 * jitter + 1)) - (int32_t)jitter) / 100);
        if (last)
            mo_dec_mark(&d, len);
        else if (run) {
            uint32_t g = mo_dec_gap(&d, busy ? len : 100000u, c), i;
            for (i = 0; i < g; i++)
                out[n++] = c[i];
        }
        if (!busy) {
            uint32_t g = mo_dec_gap(&d, 100000u, c), i;
            for (i = 0; i < g; i++)
                out[n++] = c[i];
            break;
        }
        last = k;
        run = 1;
    }
    while (n && out[n - 1] == ' ')
        n--;
    out[n] = 0;
}

static uint32_t diff(const char *a, const char *b)   /* edit distance */
{
    uint32_t row[256], la = (uint32_t)strlen(a), lb = (uint32_t)strlen(b), i, j;
    for (j = 0; j <= lb; j++)
        row[j] = j;
    for (i = 1; i <= la; i++) {
        uint32_t prev = row[0], t;
        row[0] = i;
        for (j = 1; j <= lb; j++) {
            t = row[j];
            row[j] = a[i - 1] == b[j - 1] ? prev : 1u + (prev < row[j] ? (prev < row[j - 1] ? prev : row[j - 1])
                                                                       : (row[j] < row[j - 1] ? row[j] : row[j - 1]));
            prev = t;
        }
    }
    return row[lb];
}

static void test_decoder(void)
{
    static const char TEXT[] = "THE QUICK BROWN FOX JUMPS OVER THE LAZY DOG 0123456789 .,?/=";
    static const uint32_t W[] = {5, 15, 25, 35};
    char out[256];
    uint32_t i;
    for (i = 0; i < 4; i++) {
        decode_run(TEXT, W[i], W[i], W[i], 0, out);
        CHECK(!strcmp(out, TEXT), "%u WPM exact: %s", W[i], out);
        decode_run(TEXT, W[i], W[i], W[i], 20, out);
        CHECK(!strcmp(out, TEXT), "%u WPM, +-20 %% jitter: %s", W[i], out);
    }
    decode_run("CQ CQ DE FM1 K", 20, 8, 20, 10, out);
    CHECK(!strcmp(out, "CQ CQ DE FM1 K"), "Farnsworth 20/8: %s", out);
    decode_run("<AR> <BT> <KN>", 20, 20, 20, 0, out);
    CHECK(!strcmp(out, "+ = ("), "prosigns read as their characters: %s", out);
    /* a beginner at 9 WPM, the decoder started at 20: even the gaps inside the first letter read as letter gaps, so
     * the first word is lost (why the send speed is its own setting); it has caught up by the second */
    decode_run("SOS SOS ETA", 9, 9, 20, 0, out);
    CHECK(strlen(out) >= 7 && !strcmp(out + strlen(out) - 7, "SOS ETA"), "decoder at 20, sender 9: caught up (%s)", out);
    /* started at 20, the sender 30 % slower and faster: it follows within a few characters */
    decode_run(TEXT, 14, 14, 20, 10, out);
    CHECK(diff(out, TEXT) <= 3, "decoder at 20, sender 14 (%u off): %s", diff(out, TEXT), out);
    decode_run(TEXT, 28, 28, 20, 10, out);
    CHECK(diff(out, TEXT) <= 3, "decoder at 20, sender 28 (%u off): %s", diff(out, TEXT), out);
    {
        mo_dec_t d;
        char c[2];
        uint32_t k;
        mo_dec_init(&d, 60, 60);
        for (k = 0; k < 8; k++) {
            mo_dec_mark(&d, 60);
            mo_dec_gap(&d, 60, c);
        }
        CHECK(mo_dec_idle(&d, 200) == MO_UNKNOWN, "8 dits: unknown");
        CHECK(mo_dec_idle(&d, 200) == 0, "given once");
        CHECK(mo_dec_idle(&d, 400) == ' ', "then a space");
        CHECK(mo_dec_idle(&d, 900) == 0, "one space");
        mo_dec_init(&d, 60, 60);
        mo_dec_mark(&d, 2);
        CHECK(mo_dec_pending(&d) == 1, "a 2 ms bounce is no mark");
        mo_dec_mark(&d, 60);
        mo_dec_mark(&d, 180);
        CHECK(mo_dec_ratio10(&d) == 30, "dah:dit 3.0 (%u)", mo_dec_ratio10(&d));
        CHECK(mo_dec_wpm(&d) >= 19 && mo_dec_wpm(&d) <= 21, "hears 20 WPM (%u)", mo_dec_wpm(&d));
        /* A with a long gap inside: the gap reads 2.0 dits; the letter given and its pattern kept */
        mo_dec_init(&d, 60, 60);
        mo_dec_mark(&d, 60);
        CHECK(mo_dec_gap(&d, 110, c) == 0, "110 ms inside a letter at 60: still the letter");
        mo_dec_mark(&d, 180);
        CHECK(mo_dec_gap10(&d) >= 17 && mo_dec_gap10(&d) <= 19, "gap 1.8 dits (%u)", mo_dec_gap10(&d));
        CHECK(mo_dec_idle(&d, 300) == 'A' && d.last_pat == mo_code('A'), "A, its pattern kept");
        /* a slow dit taken for a dah, then a real dah: read again as .- */
        mo_dec_init(&d, 60, 60);
        mo_dec_mark(&d, 130);
        CHECK(mo_dec_pending(&d) == 0x3u, "130 ms at a 60 ms start: first read as a dah");
        mo_dec_gap(&d, 100, c);
        mo_dec_mark(&d, 400);
        CHECK(mo_dec_pending(&d) == mo_code('A'), "the dah after it: .- (pattern %x)", mo_dec_pending(&d));
        CHECK(mo_dec_is_dah(&d, 400) && !mo_dec_is_dah(&d, 130), "the averages moved to it");
    }
}

/* ------------------------------------------------------------------- keyer --- */
/* the keyer's output from paddle scripts (dit/dah held from..to ms), decoded */
static void keyer_run(int mode, const uint32_t (*dit)[2], uint32_t ndit, const uint32_t (*dah)[2], uint32_t ndah,
                      uint32_t ms, char *out, uint32_t *marks)
{
    mo_keyer_t k;
    mo_dec_t d;
    uint32_t t, i, n = 0, run = 0;
    int last = 0;
    char c[2];
    mo_keyer_init(&k, mode, 60);
    mo_dec_init(&d, 60, 60);
    *marks = 0;
    for (t = 0; t < ms; t++) {
        int a = 0, b = 0, o;
        for (i = 0; i < ndit; i++)
            a |= t >= dit[i][0] && t < dit[i][1];
        for (i = 0; i < ndah; i++)
            b |= t >= dah[i][0] && t < dah[i][1];
        o = mo_keyer_tick(&k, a, b);
        if (o == last) {
            run++;
            continue;
        }
        if (last) {
            mo_dec_mark(&d, run);
            (*marks)++;
        } else if (run) {
            uint32_t g = mo_dec_gap(&d, run, c), j;
            for (j = 0; j < g; j++)
                out[n++] = c[j];
        }
        last = o;
        run = 1;
    }
    if (last) {
        mo_dec_mark(&d, run);
        (*marks)++;
    }
    {
        uint32_t g = mo_dec_gap(&d, 100000u, c), j;
        for (j = 0; j < g; j++)
            out[n++] = c[j];
    }
    while (n && out[n - 1] == ' ')
        n--;
    out[n] = 0;
}

static void test_keyer(void)
{
    char out[64];
    uint32_t marks;
    static const uint32_t HOLD_DIT[][2] = {{0, 290}};
    static const uint32_t SQ_DIT[][2] = {{0, 150}}, SQ_DAH[][2] = {{30, 150}};
    static const uint32_t BOTH[][2] = {{0, 400}};
    static const uint32_t A_DAH[][2] = {{0, 100}}, A_DIT[][2] = {{200, 250}};   /* T then E by hand: a dah, a dit */
    mo_keyer_t k;
    keyer_run(MO_IAMBIC_B, HOLD_DIT, 1, 0, 0, 1000, out, &marks);
    CHECK(!strcmp(out, "S") && marks == 3, "dit held 290 ms at 60: three dits, S (%s, %u)", out, marks);
    /* the squeeze let go during the dah: B adds the dit it remembered (R), A stops (A) */
    keyer_run(MO_IAMBIC_B, SQ_DIT, 1, SQ_DAH, 1, 1000, out, &marks);
    CHECK(!strcmp(out, "R"), "iambic B squeeze: R (%s)", out);
    keyer_run(MO_IAMBIC_A, SQ_DIT, 1, SQ_DAH, 1, 1000, out, &marks);
    CHECK(!strcmp(out, "A"), "iambic A squeeze: A (%s)", out);
    /* squeezed from the start, let go at 400 ms (inside the third element's gap... before it is chosen at 360: a dit
     * starts; at 480 nothing is held): dit dah dit, R */
    keyer_run(MO_IAMBIC_A, BOTH, 1, BOTH, 1, 1000, out, &marks);
    CHECK(!strcmp(out, "R") && marks == 3, "squeezed 400 ms: .-. (%s, %u)", out, marks);
    /* a dah, then a separate dit tap: N (-.) */
    keyer_run(MO_IAMBIC_B, A_DIT, 1, A_DAH, 1, 1000, out, &marks);
    CHECK(!strcmp(out, "N"), "dah then dit: N (%s)", out);
    mo_keyer_init(&k, MO_STRAIGHT, 60);
    CHECK(mo_keyer_tick(&k, 1, 0) == 1 && mo_keyer_tick(&k, 0, 1) == 1 && mo_keyer_tick(&k, 0, 0) == 0, "straight");
}

/* ------------------------------------------------------------------- learn --- */
static void test_learn(void)
{
    ln_state_t s;
    ln_round_t r;
    const ln_card_t *c;
    uint32_t i, rounds, opened = 0;
    ln_init(&s);
    CHECK(ln_valid(&s), "a new record is valid");
    CHECK(s.open == 5 && ln_new_count(&s) == 5 && ln_due_count(&s, 0) == 0, "five open, all new");
    CHECK(ln_char(0) == 'K' && ln_char(1) == 'M' && ln_index('x') == 40 && ln_index('#') == -1, "Koch order");
    ln_build(&s, 0, &r, 10, 0u, 7);
    CHECK(r.card[0].type == CARD_NEW && r.card[1].type == CARD_NEW && r.card[2].type == CARD_NEW,
          "three new characters shown first");
    CHECK(r.card[0].ch == 0 && r.card[1].ch == 1 && r.card[2].ch == 2, "K M U");
    CHECK(r.card[3].type != CARD_NEW, "then asked");
    for (i = 3; i < r.n; i++) {
        uint32_t j, k, hit = 0;
        c = &r.card[i];
        CHECK(c->dir == LN_REC && c->type == CARD_HEAR_CHOOSE, "new ones: hear and choose");
        for (j = 0; j < 4; j++) {
            hit += c->opt[j] == c->ch;
            for (k = j + 1; k < 4; k++)
                CHECK(c->opt[j] != c->opt[k], "four different choices");
            CHECK(c->opt[j] < s.open, "choices among the open ones");
        }
        CHECK(hit == 1 && c->opt[c->right] == c->ch, "the right one there once");
    }
    CHECK(r.n == 9, "a first round: 3 shown, 3 asked, the 3 new asked again later (%u)", r.n);
    CHECK(r.card[6].again && r.card[7].again && r.card[8].again && !r.card[3].again, "the repeats at the end");
    /* all right */
    while ((c = ln_card(&r)) != 0)
        ln_answer(&s, &r, 1);
    CHECK(ln_finish(&s, &r) == 0 && s.round == 1 && s.streak == 1, "round counted, streak 1");
    CHECK(s.box[0][LN_REC] == 1 && s.last[0][LN_REC] == 0, "K in box 1, not 2: the repeat does not move it again");
    CHECK(ln_due(&s, 0, 0, LN_REC) == 0, "box 1 not due one round later");
    CHECK(ln_due(&s, 0, 0, LN_SEND) == 1, "sending K is due once it was recognised");
    CHECK(ln_new_count(&s) == 2, "R E still new");
    /* muted: nothing that needs sound; by sound the lamp's rhythm, by sight the drawn code */
    ln_build(&s, 0, &r, 20, LN_MUTED, 9);
    for (i = 0; i < r.n; i++)
        CHECK(r.card[i].type == CARD_NEW || r.card[i].type == CARD_LIGHT_CHOOSE || r.card[i].type == CARD_SEE_KEY,
              "muted by sound: card %u type %u", i, r.card[i].type);
    ln_build(&s, 0, &r, 20, LN_MUTED | LN_VISUAL, 9);
    for (i = 0; i < r.n; i++)
        CHECK(r.card[i].type == CARD_NEW || r.card[i].type == CARD_CODE_CHOOSE || r.card[i].type == CARD_SEE_KEY,
              "muted by sight: card %u type %u", i, r.card[i].type);
    /* by sound, never a drawn code; by sight, the low boxes see it drawn */
    ln_build(&s, 0, &r, 20, 0, 13);
    for (i = 0; i < r.n; i++)
        CHECK(r.card[i].type != CARD_CODE_CHOOSE && r.card[i].type != CARD_LIGHT_CHOOSE, "by sound: card %u heard", i);
    ln_build(&s, 0, &r, 20, LN_VISUAL, 13);
    for (i = 0; i < r.n; i++)
        CHECK(r.card[i].dir != LN_REC || r.card[i].type == CARD_NEW || r.card[i].type == CARD_CODE_CHOOSE,
              "by sight, box 0-1: card %u drawn", i);
    /* a miss: box 0, asked again at the end; right then does not move it up */
    ln_build(&s, 0, &r, 20, 0, 11);
    while ((c = ln_card(&r)) != 0 && c->type == CARD_NEW)
        ln_answer(&s, &r, 1);
    {
        uint32_t n0 = r.n, ch = c->ch, dir = c->dir;
        ln_answer(&s, &r, 0);
        CHECK(r.n == n0 + 1 && r.card[n0].ch == ch && r.card[n0].again, "asked again at the end");
        CHECK(s.box[ch][dir] == 0, "back to box 0");
        while (r.at < n0)
            ln_answer(&s, &r, 1);
        ln_answer(&s, &r, 1);
        CHECK(s.box[ch][dir] == 0, "right after a miss: still box 0");
        CHECK(ln_finish(&s, &r) == 0 && s.streak == 2, "streak 2 (one miss in a round is over 80 %%)");
    }
    /* answering everything right opens the next groups, round by round */
    for (rounds = 0; rounds < 200 && s.open < LN_N; rounds++) {
        ln_build(&s, 0, &r, 20, 0, rounds + 100);
        while (ln_card(&r))
            ln_answer(&s, &r, 1);
        opened += (uint32_t)ln_finish(&s, &r);
    }
    CHECK(s.open == LN_N, "all 41 open after %u rounds (open %u)", rounds, s.open);
    CHECK(opened == 8, "eight groups opened (%u)", opened);
    CHECK(ln_valid(&s), "still valid");
    CHECK(s.right == s.answered - 1, "one miss counted (%u of %u)", s.right, s.answered);
    for (i = 0; i < 400 && s.box[40][LN_REC] < LN_TOP; i++) {
        ln_build(&s, 0, &r, 24, 0, i + 1000);
        while (ln_card(&r))
            ln_answer(&s, &r, 1);
        ln_finish(&s, &r);
    }
    CHECK(s.box[40][LN_REC] == LN_TOP && ln_level(&s, 40) >= 4, "X reaches the top box");
    s.box[3][LN_SEND] = 9;
    CHECK(!ln_valid(&s), "a box over 5 is not valid");
    /* a round left before any answer counts nothing */
    ln_init(&s);
    ln_build(&s, 0, &r, 10, 0, 3);
    ln_answer(&s, &r, 1);
    CHECK(ln_finish(&s, &r) == 0 && s.round == 0, "only shown: not a round");
}

/* ------------------------------------------------------------------- stats --- */
static ln_card_t *at_card(ln_round_t *r) { return r->at < r->n ? &r->card[r->at] : 0; }

static void tally_answer(ln_stats_t *t, ln_state_t *s, ln_round_t *r, int res)
{
    ln_tally(t, s, r, res);
    ln_answer(s, r, res);
}

static void test_stats(void)
{
    ln_state_t s;
    ln_stats_t t;
    ln_round_t r;
    ln_card_t *c;
    uint32_t i, rounds, asked_r = 0, asked_k = 0;
    ln_init(&s);
    ln_stats_init(&t);
    CHECK(ln_stats_valid(&t) && ln_miss_pct(&t, 0, LN_REC) == -1 && ln_hard(&t, 0, LN_REC) == 0, "new stats");
    ln_build(&s, &t, &r, 10, 0u, 7);
    tally_answer(&t, &s, &r, LN_RIGHT);  /* K shown: not counted */
    CHECK(t.asked[0][LN_REC] == 0, "a new character shown is not an answer");
    while ((c = at_card(&r)) != 0 && c->type == CARD_NEW)
        tally_answer(&t, &s, &r, LN_RIGHT);
    {
        uint32_t ch = c->ch;
        tally_answer(&t, &s, &r, LN_WRONG);
        CHECK(t.asked[ch][LN_REC] == 1 && t.wrong[ch][LN_REC] == 1 && t.lapse[ch][LN_REC] == 0,
              "first ask wrong: 1 of 1, no lapse from box 0");
        CHECK(ln_miss_pct(&t, ch, LN_REC) == 100, "100 %% missed");
        while ((c = at_card(&r)) != 0)
            tally_answer(&t, &s, &r, LN_RIGHT);
        CHECK(t.asked[ch][LN_REC] == 1, "the ask again (after hearing it) is not counted (%u)", t.asked[ch][LN_REC]);
    }
    CHECK(ln_stats_valid(&t), "still valid");
    /* by hand: the recent window and what it makes hard */
    ln_init(&s);
    ln_stats_init(&t);
    r.n = 1, r.place = 0;
    r.card[0].ch = 3, r.card[0].dir = LN_REC, r.card[0].type = CARD_HEAR_CHOOSE, r.card[0].again = 0;
#define ONE(res) (r.at = 0, ln_tally(&t, &s, &r, res))
    ONE(LN_RIGHT), ONE(LN_RIGHT), ONE(LN_RIGHT);
    CHECK(ln_hard(&t, 3, LN_REC) == 0, "three asks: too few to judge");
    ONE(LN_WRONG);
    CHECK(ln_hard(&t, 3, LN_REC) == 1 && ln_miss_pct(&t, 3, LN_REC) == 25, "1 wrong in 4: hard (%d %%)",
          ln_miss_pct(&t, 3, LN_REC));
    ONE(LN_ALMOST);
    CHECK(t.near[3][LN_REC] == 1 && ln_miss_pct(&t, 3, LN_REC) == 30, "an almost is half a miss (%d %%)",
          ln_miss_pct(&t, 3, LN_REC));
    s.box[3][LN_REC] = 4;
    ONE(LN_WRONG);
    CHECK(t.lapse[3][LN_REC] == 1 && ln_hard(&t, 3, LN_REC) == 2, "wrong from box 4: a lapse; 2.5 of 6: very hard");
    /* a hard card at the top box comes back sooner; its box stays */
    s.box[3][LN_REC] = LN_TOP;
    s.last[3][LN_REC] = 0;
    s.round = 8;
    CHECK(!ln_due(&s, 0, 3, LN_REC) && ln_due(&s, &t, 3, LN_REC), "box 5, very hard: due in 8 rounds, not 32");
    s.round = 4;
    ONE(LN_RIGHT);
    CHECK(ln_hard(&t, 3, LN_REC) == 1 && !ln_due(&s, &t, 3, LN_REC), "one right: hard, not due in 4");
    for (i = 0; i < 40; i++)
        ONE(LN_RIGHT);
    CHECK(ln_hard(&t, 3, LN_REC) == 0 && t.rq[3][LN_REC] <= LN_RECENT, "right again and again: no longer hard (%u/%u)",
          t.rm[3][LN_REC], t.rq[3][LN_REC]);
    CHECK(t.asked[3][LN_REC] == 47 && t.wrong[3][LN_REC] == 2 && t.lapse[3][LN_REC] == 1, "the totals stay");
    CHECK(ln_stats_valid(&t), "valid after the window turned");
    t.asked[3][LN_REC] = 0xFFFFu;
    ONE(LN_RIGHT);
    CHECK(t.asked[3][LN_REC] == 0x8000u && t.wrong[3][LN_REC] == 1 && ln_stats_valid(&t), "full: halved");
    t.wrong[3][LN_REC] = 60000u;
    CHECK(!ln_stats_valid(&t), "more wrong than asked: not valid");
#undef ONE
    /* a learner who misses R (index 3) one time in two: R gets asked more than K, which it never misses */
    ln_init(&s);
    ln_stats_init(&t);
    for (rounds = 0; rounds < 300; rounds++) {
        uint32_t x = rounds * 2654435761u;
        ln_build(&s, &t, &r, 20, 0, rounds + 77);
        while ((c = at_card(&r)) != 0) {
            int res = LN_RIGHT;
            x ^= x << 13, x ^= x >> 17, x ^= x << 5;
            if (c->ch == 3 && c->type != CARD_NEW && (x & 1u))
                res = LN_WRONG;
            if (rounds >= 200 && c->type != CARD_NEW && !c->again)
                asked_r += c->ch == 3, asked_k += c->ch == 0;
            tally_answer(&t, &s, &r, res);
        }
        ln_finish(&s, &r);
    }
    CHECK(ln_miss_pct(&t, 3, LN_REC) >= 30 && ln_miss_pct(&t, 0, LN_REC) == 0, "R about half missed (%d %%), K none",
          ln_miss_pct(&t, 3, LN_REC));
    CHECK(t.lapse[3][LN_REC] > 0 && ln_hard(&t, 3, LN_REC) >= 1 && ln_hard(&t, 0, LN_REC) == 0, "R hard, K not");
    CHECK(asked_r > asked_k, "R asked more often than K (%u, %u)", asked_r, asked_k);
    CHECK(ln_valid(&s) && ln_stats_valid(&t), "both valid");
    {                                    /* 0.10: the stats as a backup's bytes, and back */
        static uint8_t b[LN_STATS_BLOB_N];
        ln_stats_t u;
        const uint8_t *p = (const uint8_t *)&t;
        uint32_t k, same = 1;
        CHECK(LN_STATS_BLOB_N == 738u, "the stats blob is 738 bytes");
        ln_stats_blob(&t, b);
        CHECK(b[2 * 3 * 2] == (uint8_t)t.asked[3][LN_REC] && b[2 * 3 * 2 + 1] == (uint8_t)(t.asked[3][LN_REC] >> 8),
              "asked[3][REC] little-endian at byte 12");
        CHECK(b[LN_N * 2 * 6 + 3 * 2] == t.lapse[3][LN_REC], "lapse after the three u16 tables");
        ln_stats_init(&u);
        CHECK(ln_stats_unblob(&u, b), "it loads back");
        for (k = 0; k < sizeof t; k++)
            same &= ((const uint8_t *)&u)[k] == p[k];
        CHECK(same, "the same stats");
        b[LN_N * 2 * 2 + 1] = 0xFF;           /* wrong[0][REC] past asked */
        CHECK(!ln_stats_unblob(&u, b) && ln_stats_valid(&u), "a blob that does not make sense: refused, unchanged");
    }
}

/* ----------------------------------------------------------------- content --- */
static int playable(const char *s)       /* only characters with a code, spaces and prosign brackets */
{
    for (; *s; s++)
        if (*s != ' ' && *s != '<' && *s != '>' && !mo_code(*s))
            return 0;
    return 1;
}

static void test_content(void)
{
    ct_gen_t g;
    char line[CT_LINE_MAX + 1];
    const char *gloss;
    uint32_t p, i, k;
    ct_init(&g, 42);
    for (p = 0; p < LP_N; p++)
        for (i = 0; i < 60; i++) {
            ct_line(&g, (int)p, 5, line, &gloss);
            CHECK(line[0] && strlen(line) <= CT_LINE_MAX, "%s line %u: length %u", LP_NAME[p], i, (unsigned)strlen(line));
            CHECK(playable(line), "%s line %u playable: %s", LP_NAME[p], i, line);
            CHECK((p == LP_ABBR) == (gloss != 0), "%s: a meaning only for abbreviations", LP_NAME[p]);
            if (p == LP_KOCH)
                for (k = 0; line[k]; k++)
                    CHECK(line[k] == ' ' || ln_index(line[k]) < 5, "Koch groups only from the 5 open: %s", line);
        }
    ct_init(&g, 7);
    ct_line(&g, LP_QSO, 0, line, &gloss);
    CHECK(!strncmp(line, "CQ CQ CQ DE ", 12), "a QSO starts with CQ: %s", line);
    for (i = 0; i < 5; i++)
        ct_line(&g, LP_QSO, 0, line, &gloss);
    CHECK(strstr(line, "<SK>") != 0, "and ends with <SK>: %s", line);
    ct_line(&g, LP_QSO, 0, line, &gloss);
    CHECK(!strncmp(line, "CQ CQ CQ DE ", 12), "then a new one: %s", line);
    for (i = 0; i < CT_PHRASE_WHITE_N; i++)
        CHECK(ct_gloss(CT_PHRASE_WHITE[i]) && playable(CT_PHRASE_WHITE[i]), "phrase %s has a meaning", CT_PHRASE_WHITE[i]);
    for (i = 0; i < CT_PHRASE_BLACK_N; i++)
        CHECK(ct_gloss(CT_PHRASE_BLACK[i]) && playable(CT_PHRASE_BLACK[i]), "phrase %s has a meaning", CT_PHRASE_BLACK[i]);
    CHECK(ct_gloss("XYZ") == 0, "no meaning for XYZ");
}


/* ------------------------------------------------------------------- judge --- */
static mo_judge_t judge(const char *ch, const uint16_t *mark, uint32_t n, uint32_t gap, uint32_t dit_est)
{
    uint16_t g[8];
    uint32_t i;
    for (i = 0; i < 8; i++)
        g[i] = (uint16_t)(i ? gap : 0u);
    return mo_judge(mark, g, n, mo_code(ch[0]), dit_est);
}

static void test_judge(void)
{
    mo_dec_t d;
    mo_judge_t j;
    static const uint16_t m180[2] = {180, 180}, m60[2] = {60, 60}, a13[2] = {100, 300}, a12[2] = {100, 200};
    static const uint16_t slow_a[2] = {240, 720}, a_close[2] = {150, 190}, a_flat[2] = {150, 150};
    static const uint16_t e150[1] = {150}, t180[1] = {180}, t110[1] = {110}, extra[3] = {100, 300, 100};
    static const uint16_t m_mixed[2] = {80, 240};
    /* a hand imitating 20 WPM (dah 180 ms) with SEND at 10 (the old decoder's line was 240 ms) */
    j = judge("M", m180, 2, 60, 90);
    CHECK(j.verdict == MJ_RIGHT, "M as two 180 ms dahs: right (%u)", j.verdict);
    j = judge("I", m60, 2, 60, 90);
    CHECK(j.verdict == MJ_RIGHT, "I as two 60 ms dits: right");
    j = judge("T", t180, 1, 0, 90);
    CHECK(j.verdict == MJ_RIGHT, "T 180 ms: right");
    j = judge("E", e150, 1, 0, 90);
    CHECK(j.verdict == MJ_RIGHT, "E 150 ms on a 90 ms hand: right");
    j = judge("T", t110, 1, 0, 90);
    CHECK(j.verdict == MJ_WRONG, "T 110 ms on a 90 ms hand: a dit");
    j = judge("M", m_mixed, 2, 80, 90);
    CHECK(j.verdict == MJ_WRONG, "M keyed dit-dah: wrong");
    j = judge("A", a13, 2, 100, 100);
    CHECK(j.verdict == MJ_RIGHT && j.score >= 85, "A at 1:3, gap 1: great (%u)", j.score);
    j = judge("A", a12, 2, 100, 100);
    CHECK(j.verdict == MJ_RIGHT && j.score < 65 && j.hint == MH_DAH_SHORT, "A at 1:2: right, close, dahs short (%u %u)",
          j.score, j.hint);
    j = judge("A", slow_a, 2, 240, 60);
    CHECK(j.verdict == MJ_RIGHT && j.score >= 85, "A at 5 WPM to a 20 WPM prompt: right by its own rhythm");
    j = judge("A", a_close, 2, 100, 100);
    CHECK(j.verdict == MJ_ALMOST && j.hint == MH_DAH_SHORT, "A 150/190: almost, the dah short (%u %u)", j.verdict,
          j.hint);
    j = judge("A", a_flat, 2, 100, 100);
    CHECK(j.verdict == MJ_WRONG, "A 150/150: wrong");
    j = judge("A", extra, 3, 100, 100);
    CHECK(j.verdict == MJ_WRONG && j.hint == MH_EXTRA, "an extra mark");
    j = judge("A", a13, 1, 100, 100);
    CHECK(j.verdict == MJ_WRONG && j.hint == MH_MISSING, "a mark missing");
    j = judge("A", a13, 2, 280, 100);
    CHECK(j.verdict == MJ_ALMOST && j.hint == MH_GAP_LONG, "a gap inside near a letter's: almost (%u %u)", j.verdict,
          j.hint);
    j = judge("A", a13, 2, 100, 100);
    CHECK(j.dit == 100, "the answer's dit (%u)", j.dit);
    /* the hand carried */
    mo_dec_init(&d, 120, 120);
    mo_dec_mark(&d, 60);
    mo_dec_restart(&d);
    CHECK(d.pat == 1 && d.marks == 0 && d.dit_avg < 120, "restart keeps the averages, drops the character");
    mo_dec_init(&d, 120, 120);
    mo_dec_teach(&d, m180, 2, mo_code('M'));
    CHECK(d.dah_avg < 360 && d.dah_avg >= 2 * d.dit_avg, "taught: the dahs move down (%u %u)", d.dit_avg, d.dah_avg);
}

static void test_learn_hand(void)
{
    ln_state_t s, t;
    ln_round_t r;
    const ln_card_t *c;
    uint8_t blob[LN_BLOB_N];
    uint32_t i, n;
    ln_init(&s);
    /* almost: the box stays, asked again */
    ln_build(&s, 0, &r, 10, 0u, 3);
    while ((c = ln_card(&r)) != 0 && c->type == CARD_NEW)
        ln_answer(&s, &r, LN_RIGHT);
    ln_answer(&s, &r, LN_RIGHT);
    n = r.n;
    i = r.card[r.at].ch;
    ln_answer(&s, &r, LN_ALMOST);
    CHECK(r.n == n + 1 && r.near == 1 && r.card[r.n - 1].again, "almost: asked again");
    CHECK(s.box[i][LN_REC] == 0 && s.last[i][LN_REC] == 0, "almost: no box moved");
    while (ln_card(&r))
        ln_answer(&s, &r, LN_RIGHT);
    ln_finish(&s, &r);
    CHECK(ln_valid(&s), "valid after a round with an almost");
    /* by hand */
    ln_set_level(&s, 7, 4);
    CHECK(s.open == 10 && s.box[7][LN_REC] == 4 && s.box[7][LN_SEND] == 4, "a level on a closed one opens its group");
    CHECK(s.box[5][LN_REC] == 2 && s.box[5][LN_SEND] == 1 && ln_valid(&s), "the others opened at the line");
    ln_set_level(&s, 7, 0);
    CHECK(s.last[7][LN_REC] == LN_NEVER && ln_new_count(&s) >= 1, "level 0: new again");
    ln_mark_known(&s, 12);
    CHECK(s.open == 15 && s.box[12][LN_REC] == 3 && s.box[12][LN_SEND] == 2 && ln_valid(&s), "marked known");
    ln_open_to(&s, 23);
    CHECK(s.open == 25 && ln_valid(&s), "open to 23: 25");
    ln_open_to(&s, 10);
    CHECK(s.open == 10 && s.box[12][LN_REC] == 0 && s.last[12][LN_REC] == LN_NEVER && ln_valid(&s), "closed again");
    ln_step_back(&s);
    CHECK(s.box[5][LN_REC] == 1 && s.box[5][LN_SEND] == 0 && ln_valid(&s), "a step back");
    /* placement */
    ln_init(&s);
    ln_build(&s, 0, &r, 20, LN_PLACE, 9);
    CHECK(r.n == LN_PLACE_N && r.place, "placement: ten cards (%u)", r.n);
    for (i = 0; i < r.n; i++) {
        uint32_t k;
        CHECK(r.card[i].ch >= 5 && r.card[i].ch < 15 && r.card[i].type == CARD_HEAR_CHOOSE, "the next two groups");
        for (k = 0; k < 4; k++)
            CHECK(r.card[i].opt[k] < 15, "choices among them");
    }
    while ((c = ln_card(&r)) != 0)       /* the first group all right, one of the second wrong */
        ln_answer(&s, &r, c->ch != 12);
    CHECK(ln_finish(&s, &r) == 0 && s.round == 0, "a placement is no round");
    CHECK(s.open == 5 && s.box[5][LN_REC] == 0, "nothing changed before it is applied");
    CHECK(ln_place_count(&r) == 9, "nine known");
    n = ln_place_apply(&s, &r);
    CHECK(s.open == 10 && n == 5 && s.box[5][LN_REC] == 3 && s.box[10][LN_REC] == 0 && ln_valid(&s),
          "group 2 opened and known; group 3 stays shut (%u %u)", s.open, n);
    /* weak ones repeat before strong ones fill */
    ln_init(&s);
    s.open = 10;
    s.round = 20;
    for (i = 0; i < 10; i++) {
        s.box[i][LN_REC] = i < 5 ? 4 : 0;   /* K M U R E known, S N A P T new-ish */
        s.box[i][LN_SEND] = i < 5 ? 3 : 0;
        s.last[i][LN_REC] = s.last[i][LN_SEND] = 19;
    }
    ln_build(&s, 0, &r, 20, 0u, 5);
    {
        uint32_t weakn = 0, strongn = 0;
        for (i = 0; i < r.n; i++)
            if (r.card[i].ch >= 5)
                weakn++;
            else
                strongn++;
        CHECK(r.n == 20 && weakn == 20 && strongn == 0,
              "ten weak cards due, each twice; no known letter as fill (%u weak, %u known)", weakn, strongn);
    }
    /* a backup */
    s.answered = 1234, s.right = 1000, s.streak = 3;
    ln_blob(&s, blob);
    CHECK(ln_unblob(&t, blob) && !memcmp(&t, &s, sizeof s), "a backup round trip");
    blob[4] = 99;
    CHECK(!ln_unblob(&t, blob), "nonsense refused");
}

int main(void)
{
    test_table();
    test_timing();
    test_player_queue();
    test_decoder();
    test_keyer();
    test_learn();
    test_judge();
    test_learn_hand();
    test_stats();
    test_content();
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
