#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "common.h"

// TF-IDF: for each word, every document that has it gets (1 + log(freq)) * log(total docs / docs with the word),
// so rare words count for much more than words like "the" that are in almost every document.
// The log on freq (sublinear TF) stops one word repeated many times from outweighing the other words:
// a word used 6 times scores 2.8x a single use, not 6x.
// weights[i] multiplies word i's score (how it was matched: exact 1, fuzzy 1/(1 + distance), prefix 1);
// weights == NULL means every word counts 1.
// scores[d] is set for every document; matched[d] = 1 if document d has at least one of the words.
// This is the one ranking formula used by the menu search, the evaluation and the benchmark.
void score_terms(const Index *idx, char terms[][MAX_WORD_LEN], const double *weights, int n,
                 double *scores, unsigned char *matched)
{
    for (int d = 0; d < idx->num_docs; d++) {
        scores[d] = 0.0;
        matched[d] = 0;
    }
    for (int i = 0; i < n; i++) {
        Term *t = index_lookup(idx, terms[i]);
        if (t == NULL || t->doc_count == 0) {
            continue;
        }
        double idf = log((double)idx->num_docs / t->doc_count);
        double w = (weights != NULL) ? weights[i] : 1.0;
        for (Posting *p = t->first; p != NULL; p = p->next) {
            if (p->doc_id >= 0 && p->doc_id < idx->num_docs) {
                double tf = (p->freq > 0) ? 1.0 + log((double)p->freq) : 0.0;
                scores[p->doc_id] += w * tf * idf;
                matched[p->doc_id] = 1;
            }
        }
    }
}

typedef struct {
    double score;
    int    doc;
} Ranked;

// higher score first; equal scores: lower document ID first
static int compare_ranked(const void *a, const void *b)
{
    const Ranked *x = a;
    const Ranked *y = b;
    if (x->score != y->score) {
        return (x->score < y->score) ? 1 : -1;
    }
    return (x->doc > y->doc) - (x->doc < y->doc);
}

// puts the IDs of the k best matched documents in out[], best first. Returns how many.
// Every document that has a query word is ranked, even when its score is 0
// (a word in every document has idf 0), so no matching document is ever left out.
int rank_top_k(const Index *idx, const double *scores, const unsigned char *matched,
               int k, int *out)
{
    if (k <= 0) {
        return 0;
    }
    Ranked *list = xmalloc((size_t)(idx->num_docs > 0 ? idx->num_docs : 1) * sizeof(Ranked));
    int n = 0;
    for (int d = 0; d < idx->num_docs; d++) {
        if (matched[d]) {
            list[n].score = scores[d];
            list[n].doc = d;
            n++;
        }
    }
    qsort(list, (size_t)n, sizeof(Ranked), compare_ranked);

    int limit = (k < n) ? k : n;
    for (int i = 0; i < limit; i++) {
        out[i] = list[i].doc;
    }
    free(list);
    return limit;
}

// scores the index words in terms[] (weights as in score_terms) and returns the k best documents in out[]
int search_terms(const Index *idx, char terms[][MAX_WORD_LEN], const double *weights, int n,
                 int k, int *out)
{
    if (idx == NULL || idx->num_docs == 0 || n <= 0 || k <= 0) {
        return 0;
    }
    double *scores = xmalloc((size_t)idx->num_docs * sizeof(double));
    unsigned char *matched = xmalloc((size_t)idx->num_docs);
    score_terms(idx, terms, weights, n, scores, matched);
    int found = rank_top_k(idx, scores, matched, k, out);
    free(scores);
    free(matched);
    return found;
}

// ranked search for a plain query: splits it into its distinct words, then search_terms
int placeholder_search(const Index *idx, const char *query, int k, int *out_doc_ids)
{
    if (idx == NULL || query == NULL || k <= 0 || out_doc_ids == NULL) {
        return 0;
    }

    // split the query words and remove duplicates
    const char *p = query;
    char word[MAX_WORD_LEN];
    char words[MAX_QUERY_WORDS][MAX_WORD_LEN];
    int num_words = 0;

    while (next_token(&p, word)) {
        int is_dup = 0;
        for (int i = 0; i < num_words; i++) {
            if (strcmp(words[i], word) == 0) {
                is_dup = 1;
                break;
            }
        }
        if (!is_dup && num_words < MAX_QUERY_WORDS) {
            strcpy(words[num_words], word);
            num_words++;
        }
    }

    // no real words (for example "!!!") means no results
    return search_terms(idx, words, NULL, num_words, k, out_doc_ids);
}
