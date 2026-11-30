#include <string.h>
#include "common.h"

static int min3(int a, int b, int c)
{
    int m = a;
    if (b < m) m = b;
    if (c < m) m = c;
    return m;
}

// Levenshtein distance between a and b, but gives up early:
// returns the real distance if it is <= max, otherwise returns max + 1
int edit_distance_bounded(const char *a, const char *b, int max)
{
    int la = (int)strlen(a);
    int lb = (int)strlen(b);

    // words longer than we ever store can't be compared in our rows
    if (la >= MAX_WORD_LEN || lb >= MAX_WORD_LEN) {
        return max + 1;
    }

    // the lengths alone already need more than max insertions/deletions
    if (abs(la - lb) > max) {
        return max + 1;
    }

    int prev[MAX_WORD_LEN + 1];
    int curr[MAX_WORD_LEN + 1];

    // first row: "" into b takes j insertions
    for (int j = 0; j <= lb; j++) {
        prev[j] = j;
    }

    for (int i = 1; i <= la; i++) {
        curr[0] = i;                 // first column: a's first i letters into "" takes i deletions
        int row_min = curr[0];

        for (int j = 1; j <= lb; j++) {
            int cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
            curr[j] = min3(prev[j] + 1,          // delete
                           curr[j - 1] + 1,      // insert
                           prev[j - 1] + cost);  // keep or replace
            if (curr[j] < row_min) {
                row_min = curr[j];
            }
        }

        // every cell is already too big, so the answer will be too
        if (row_min > max) {
            return max + 1;
        }

        memcpy(prev, curr, (size_t)(lb + 1) * sizeof(int));
    }

    return (prev[lb] > max) ? max + 1 : prev[lb];
}


// sorts matches by distance, then by how common the word is, then alphabetically
static int compare_matches(const void *a, const void *b)
{
    const FuzzyMatch *ma = a;
    const FuzzyMatch *mb = b;
    if (ma->dist != mb->dist) {
        return ma->dist - mb->dist;           // closer first
    }
    if (ma->doc_count != mb->doc_count) {
        return mb->doc_count - ma->doc_count; // more common first (b - a = descending)
    }
    return strcmp(ma->word, mb->word);        // then alphabetical, so the order is always the same
}

// finds every word in the index within max_dist edits of word.
// fills out[] (up to max_out), closest first. Returns how many were stored.
int fuzzy_terms(const Index *idx, const char *word, int max_dist,
                FuzzyMatch *out, int max_out)
{
    int n = 0;

    for (int b = 0; b < NUM_BUCKETS; b++) {
        for (Term *t = idx->buckets[b]; t != NULL; t = t->next) {
            int d = edit_distance_bounded(word, t->text, max_dist);
            if (d <= max_dist && n < max_out) {
                strcpy(out[n].word, t->text);
                out[n].dist = d;
                out[n].doc_count = t->doc_count;
                n++;
            }
        }
    }

    qsort(out, (size_t)n, sizeof(FuzzyMatch), compare_matches);
    return n;
}