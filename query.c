// Query parsing for the menu search: "quoted phrases", prefix* words, normal words, fuzzy matching.
// The raw text is split here BEFORE next_token, because next_token drops both '"' and '*'.

#include <ctype.h>
#include <string.h>
#include "common.h"

enum { PART_WORD, PART_PREFIX, PART_PHRASE };

typedef struct {
    int  type;
    char text[QUERY_TEXT_LEN];   // one clean word, a prefix, or the phrase's words
} QueryPart;

#define MAX_PARTS 64

// adds a message line to plan->notes
static void add_note(QueryPlan *plan, const char *msg)
{
    size_t used = strlen(plan->notes);
    if (used + strlen(msg) + 2 < sizeof plan->notes) {
        strcat(plan->notes, msg);
        strcat(plan->notes, "\n");
    }
}

// weight of a fuzzy match: 1 for the word itself, 1/2 one edit away, 1/3 two edits away
static double fuzzy_weight(int dist)
{
    return 1.0 / (1.0 + dist);
}

// adds word to plan->terms with the given weight, as part of typed word `group`. If it is already
// there it keeps its first group and the larger weight, so a word typed exactly is never weakened
// by also being someone else's fuzzy match.
static void add_term(QueryPlan *plan, const char *word, double weight, int group)
{
    for (int i = 0; i < plan->n_terms; i++) {
        if (strcmp(plan->terms[i], word) == 0) {
            if (weight > plan->weights[i]) {
                plan->weights[i] = weight;
            }
            return;
        }
    }
    if (plan->n_terms < MAX_QUERY_TERMS) {
        str_copy(plan->terms[plan->n_terms], MAX_WORD_LEN, word);
        plan->weights[plan->n_terms] = weight;
        plan->groups[plan->n_terms] = group;
        plan->n_terms++;
    }
}

static int add_part(QueryPart *parts, int *n, int type, const char *text, QueryPlan *plan)
{
    if (*n == MAX_PARTS) {
        snprintf(plan->error, sizeof plan->error, "The query is too long (more than %d parts).", MAX_PARTS);
        return 0;
    }
    parts[*n].type = type;
    str_copy(parts[*n].text, sizeof parts[*n].text, text);
    (*n)++;
    return 1;
}

// splits text into clean words with next_token. Returns how many (at most max).
static int clean_words(const char *text, char words[][MAX_WORD_LEN], int max)
{
    const char *p = text;
    char w[MAX_WORD_LEN];
    int n = 0;
    while (next_token(&p, w)) {
        if (n < max) {
            strcpy(words[n], w);
        }
        n++;
    }
    return n;
}

// splits the raw query into words, prefixes and phrases. Returns the number of parts, -1 on error.
static int parse_query(const char *raw, QueryPart *parts, QueryPlan *plan)
{
    int n = 0;
    const char *p = raw;
    char words[MAX_QUERY_TERMS][MAX_WORD_LEN];

    while (*p != '\0') {
        if (isspace((unsigned char)*p)) {
            p++;
            continue;
        }

        if (*p == '"') {
            const char *close = strchr(p + 1, '"');
            if (close == NULL) {
                snprintf(plan->error, sizeof plan->error,
                         "Unclosed quote: add a closing \" after the phrase.");
                return -1;
            }
            char inner[QUERY_TEXT_LEN];
            size_t len = (size_t)(close - (p + 1));
            if (len >= sizeof inner) {
                len = sizeof inner - 1;
            }
            memcpy(inner, p + 1, len);
            inner[len] = '\0';
            p = close + 1;

            int nw = clean_words(inner, words, MAX_QUERY_TERMS);
            if (nw == 0) {
                snprintf(plan->error, sizeof plan->error, "Empty quotes: put words inside \"...\".");
                return -1;
            }
            if (nw > MAX_PHRASE_WORDS) {
                snprintf(plan->error, sizeof plan->error,
                         "A phrase can have at most %d words.", MAX_PHRASE_WORDS);
                return -1;
            }
            if (nw == 1) {   // a single quoted word is just a word
                if (!add_part(parts, &n, PART_WORD, words[0], plan)) {
                    return -1;
                }
                continue;
            }
            // store the phrase as its clean words, so "Boundary-Layer" becomes "boundary layer"
            char phrase[QUERY_TEXT_LEN] = "";
            for (int i = 0; i < nw; i++) {
                if (i > 0) {
                    strcat(phrase, " ");
                }
                strcat(phrase, words[i]);
            }
            if (!add_part(parts, &n, PART_PHRASE, phrase, plan)) {
                return -1;
            }
            continue;
        }

        // a plain token runs until whitespace or a quote
        char token[QUERY_TEXT_LEN];
        size_t len = 0;
        while (*p != '\0' && !isspace((unsigned char)*p) && *p != '"') {
            if (len + 1 < sizeof token) {
                token[len++] = *p;
            }
            p++;
        }
        token[len] = '\0';

        int is_prefix = (len > 0 && token[len - 1] == '*');
        while (len > 0 && token[len - 1] == '*') {
            token[--len] = '\0';
        }
        int nw = clean_words(token, words, MAX_QUERY_TERMS);
        if (nw > MAX_QUERY_TERMS) {
            nw = MAX_QUERY_TERMS;
        }
        if (is_prefix && nw == 0) {
            snprintf(plan->error, sizeof plan->error,
                     "A * needs letters before it, for example comput*");
            return -1;
        }
        for (int i = 0; i < nw; i++) {
            // in "heat-trans*" only the last word is the prefix
            int type = (is_prefix && i == nw - 1) ? PART_PREFIX : PART_WORD;
            if (!add_part(parts, &n, type, words[i], plan)) {
                return -1;
            }
        }
    }

    if (n == 0) {
        snprintf(plan->error, sizeof plan->error, "Empty query: type at least one word.");
        return -1;
    }
    return n;
}

// turns the parts into index words (plan->terms). fuzzy_all: every word gets all its fuzzy matches.
// Returns 0, or -1 on an error the user has to fix (plan->error).
static int expand_parts(const Index *idx, const QueryPart *parts, int n, int fuzzy_all, QueryPlan *plan)
{
    FuzzyMatch m[MAX_FUZZY_MATCHES];
    char msg[QUERY_TEXT_LEN + 128];

    for (int i = 0; i < n; i++) {
        const QueryPart *part = &parts[i];

        if (part->type == PART_PHRASE) {
            char words[MAX_PHRASE_WORDS][MAX_WORD_LEN];
            int nw = clean_words(part->text, words, MAX_PHRASE_WORDS);
            for (int j = 0; j < nw && j < MAX_PHRASE_WORDS; j++) {
                add_term(plan, words[j], 1.0, plan->n_groups++);   // phrase words: exact, one group each
            }
            if (plan->n_phrases == MAX_QUERY_PHRASES) {
                snprintf(plan->error, sizeof plan->error,
                         "A query can have at most %d phrases.", MAX_QUERY_PHRASES);
                return -1;
            }
            str_copy(plan->phrases[plan->n_phrases], QUERY_TEXT_LEN, part->text);
            plan->n_phrases++;
            continue;
        }

        // a word or prefix: it and all its expansions form one group
        int group = plan->n_groups++;
        if (part->type == PART_PREFIX) {
            int k = prefix_terms(idx, part->text, m, MAX_FUZZY_MATCHES);
            if (k < 0) {
                snprintf(plan->error, sizeof plan->error,
                         "\"%.63s*\" is too short: a prefix needs at least %d letters.",
                         part->text, MIN_PREFIX_LEN);
                return -1;
            }
            if (k == 0) {
                snprintf(msg, sizeof msg, "No words start with \"%s\"", part->text);
                add_note(plan, msg);
            }
            for (int j = 0; j < k; j++) {
                add_term(plan, m[j].word, 1.0, group);   // prefix matches count fully
            }
        } else if (fuzzy_all) {
            int k = fuzzy_terms(idx, part->text, MAX_FUZZY_DIST, m, MAX_FUZZY_MATCHES);
            if (k == 0) {
                snprintf(msg, sizeof msg, "No match for \"%s\"", part->text);
                add_note(plan, msg);
            }
            for (int j = 0; j < k; j++) {
                add_term(plan, m[j].word, fuzzy_weight(m[j].dist), group);
            }
        } else if (index_lookup(idx, part->text) != NULL) {
            add_term(plan, part->text, 1.0, group);
        } else {
            int k = fuzzy_terms(idx, part->text, MAX_FUZZY_DIST, m, MAX_FUZZY_MATCHES);
            if (k > 0) {
                snprintf(msg, sizeof msg, "No exact match for \"%s\", using \"%s\"",
                         part->text, m[0].word);
                add_term(plan, m[0].word, fuzzy_weight(m[0].dist), group);
            } else {
                snprintf(msg, sizeof msg, "No match for \"%s\"", part->text);
            }
            add_note(plan, msg);
        }
    }
    return 0;
}

// ranks the expanded words, keeping only documents that contain every phrase
static int rank_plan(const Index *idx, QueryPlan *plan, int k, int *out)
{
    if (plan->n_terms == 0 || idx->num_docs == 0) {
        return 0;
    }
    double *scores = xmalloc((size_t)idx->num_docs * sizeof(double));
    unsigned char *matched = xmalloc((size_t)idx->num_docs);
    score_terms(idx, plan->terms, plan->weights, plan->groups, plan->n_terms, scores, matched);

    if (plan->n_phrases > 0) {
        int *counts = xmalloc((size_t)idx->num_docs * sizeof(int));
        for (int i = 0; i < plan->n_phrases; i++) {
            int checked = 0;
            int found = phrase_search(idx, plan->phrases[i], counts, &checked);
            char msg[QUERY_TEXT_LEN + 96];
            snprintf(msg, sizeof msg, "Phrase \"%s\": in %d documents (%d files checked)",
                     plan->phrases[i], found < 0 ? 0 : found, checked);
            add_note(plan, msg);
            for (int d = 0; d < idx->num_docs; d++) {
                if (counts[d] <= 0) {
                    matched[d] = 0;
                }
            }
        }
        free(counts);
    }

    int n = rank_top_k(idx, scores, matched, k, out);
    free(scores);
    free(matched);
    return n;
}

static void build_expanded(QueryPlan *plan)
{
    plan->expanded[0] = '\0';
    for (int i = 0; i < plan->n_terms; i++) {
        if (i > 0) {
            strcat(plan->expanded, " ");
        }
        strcat(plan->expanded, plan->terms[i]);
    }
}

// runs a menu query. Returns the number of results put in out[] (best first),
// or -1 if the query could not be run (plan->error says why).
// plan->notes collects messages for the user, plan->terms the index words that were used.
int run_query(const Index *idx, const char *raw, int fuzzy_on, int k, int *out, QueryPlan *plan)
{
    memset(plan, 0, sizeof *plan);
    plan->fuzzy_on = fuzzy_on;
    if (raw == NULL) {
        raw = "";
    }

    QueryPart parts[MAX_PARTS];
    int n = parse_query(raw, parts, plan);
    if (n < 0) {
        return -1;
    }
    if (expand_parts(idx, parts, n, fuzzy_on, plan) != 0) {
        return -1;
    }
    int found = rank_plan(idx, plan, k, out);

    // nothing found: try once more with fuzzy matching on every word
    if (found == 0 && !fuzzy_on) {
        int has_words = 0;
        for (int i = 0; i < n; i++) {
            if (parts[i].type == PART_WORD) {
                has_words = 1;
            }
        }
        if (has_words) {
            QueryPlan retry;
            memset(&retry, 0, sizeof retry);
            retry.fuzzy_on = fuzzy_on;
            if (expand_parts(idx, parts, n, 1, &retry) == 0) {
                found = rank_plan(idx, &retry, k, out);
                if (found > 0) {
                    char notes[QUERY_NOTE_LEN];
                    str_copy(notes, sizeof notes, plan->notes);
                    *plan = retry;
                    str_copy(plan->notes, sizeof plan->notes, notes);
                    add_note(plan, "No results, so every word was retried with fuzzy matching.");
                    plan->fuzzy_retry = 1;
                }
            }
        }
    }
    build_expanded(plan);
    return found;
}
