// ADVANCED FEATURE: tests for MAP, NDCG and the sorted index (Zoyal Ahmed Khan)

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "common.h"

static int failures = 0;

static void check(const char *name, int ok) { // prints PASS or FAIL for one check
    if (ok) {
        printf("%-58s PASS\n", name);
    } else {
        printf("%-58s FAIL\n", name);
        failures++;
    }
}

static int close_to(double a, double b) { // doubles are never exactly equal so allow a tiny difference
    return fabs(a - b) < 0.0001;
}

static void test_metrics(void) { // relevant docs are 9, 3, 8. the search returned 5, 9, 7, 3 (hits at rank 2 and 4)
    int results[] = {5, 9, 7, 3};
    int relevant[] = {9, 3, 8};

    check("AP@4 = 0.3333 (hits at rank 2 and 4)", close_to(average_precision_at_k(results, 4, 4, relevant, 3), 1.0 / 3.0));
    check("NDCG@4 = 0.4982 (same example)", close_to(ndcg_at_k(results, 4, 4, relevant, 3), 0.49820));

    int perfect[] = {9, 3, 8, 5}; // a perfect ranking scores exactly 1
    check("perfect ranking: AP@4 = 1", close_to(average_precision_at_k(perfect, 4, 4, relevant, 3), 1.0)); 
    check("perfect ranking: NDCG@4 = 1", close_to(ndcg_at_k(perfect, 4, 4, relevant, 3), 1.0));

    int miss[] = {1, 2, 4, 5}; // nothing relevant found scores 0
    check("no relevant results: AP = 0", close_to(average_precision_at_k(miss, 4, 4, relevant, 3), 0.0));
    check("no relevant results: NDCG = 0", close_to(ndcg_at_k(miss, 4, 4, relevant, 3), 0.0));

    check("n_relevant = 0 gives 0 (no divide by zero)", ndcg_at_k(results, 4, 4, relevant, 0) == 0.0 && average_precision_at_k(results, 4, 4, relevant, 0) == 0.0);
    check("k = 0 gives 0", ndcg_at_k(results, 4, 0, relevant, 3) == 0.0);

    check("AP@2 = 0.25 (only top 2 are looked at)", close_to(average_precision_at_k(results, 4, 2, relevant, 3), 0.25)); // k smaller than the list, only the top 2 count (hit at rank 2 only)
    check("NDCG@2 = 0.3869", close_to(ndcg_at_k(results, 4, 2, relevant, 3), 0.38685));

    int one[] = {9}; // fewer results than k, the missing slots score nothing
    check("only 1 result returned, it is relevant: AP@4 = 1/3", close_to(average_precision_at_k(one, 1, 4, relevant, 3), 1.0 / 3.0));
}

// test: the sorted index must give the same answers as the hash index
#define VOCAB 300
#define DOCS 60

static int same_postings(const Term *h, const SortedTerm *s, const SortedIndex *si) { // compares one hash term with the sorted term
    if ((*h).doc_count != (*s).doc_count) {
        return 0;
    }
    const Posting *p = (*h).first;
    for (int i = 0; i < (*s).doc_count; i++, p = (*p).next) {
        if (p == NULL) {
            return 0;
        }
        if ((*p).doc_id != (*si).postings[(*s).first + i].doc_id) {
            return 0;
        }
        if ((*p).freq != (*si).postings[(*s).first + i].freq) {
            return 0;
        }
    }
    return p == NULL; // hash list must end at the same place
}

static void test_sorted_vs_hash(void) {
    srand(12345);
    static char vocab[VOCAB][12];
    for (int i = 0; i < VOCAB; i++) {
        snprintf(vocab[i], sizeof vocab[i], "w%d", i * 7 + 1); // w1, w8, w15... and so on
    }

    // random token stream, DOCS number of documents with 20 to 80 tokens each
    long cap = DOCS * 80;
    const char **words = malloc(cap * sizeof(char *));
    int *docs = malloc(cap * sizeof(int));
    if (words == NULL || docs == NULL) {
        check("memory for the token list", 0);
        free(words);
        free(docs);
        return;
    }
    long n = 0;

    Index idx;
    index_init(&idx);
    for (int d = 0; d < DOCS; d++) {
        int id = index_add_document(&idx, "doc");
        int len = 20 + rand() % 61;
        for (int i = 0; i < len; i++) {
            const char *w = vocab[rand() % VOCAB];
            idx.docs[id].total_terms++;
            index_add_term(&idx, w, id);
            words[n] = w;
            docs[n] = d;
            n++;
        }
    }

    SortedIndex si;
    int rc = sorted_build(&si, words, docs, n);
    check("sorted_build succeeds", rc == 0);
    check("same number of unique terms", si.num_terms == idx.unique_terms);
    check("same number of postings", si.num_postings == idx.posting_count);

    int ascending = 1;
    for (int i = 1; i < si.num_terms; i++) {
        if (strcmp(si.terms[i - 1].text, si.terms[i].text) >= 0) {
            ascending = 0;
        }
    }
    check("terms are strictly in alphabetical order", ascending);

    int all_same = 1; // every word should be found in both with identical postings
    int all_found = 1;
    for (int i = 0; i < VOCAB; i++) { 
        const Term *h = index_lookup(&idx, vocab[i]);
        const SortedTerm *s = sorted_lookup(&si, vocab[i]);
        if ((h == NULL) != (s == NULL)) {
            all_found = 0;
        } else if (h != NULL && !same_postings(h, s, &si)) {
            all_same = 0;
        }
    }
    check("every vocabulary word: found by both or by neither", all_found);
    check("every found word: identical doc ids and frequencies", all_same);

    // words that are not in the index must give NULL
    check("missing word 'aaa' (sorts before all) -> NULL", sorted_lookup(&si, "aaa") == NULL);
    check("missing word 'w2' (sorts in the middle) -> NULL", sorted_lookup(&si, "w2") == NULL);
    check("missing word 'zzz' (sorts after all) -> NULL", sorted_lookup(&si, "zzz") == NULL);

    check("memory estimates are non-zero", sorted_memory_bytes(&si) > 0 && hash_index_memory_bytes(&idx) > 0);

    // edge cases, empty index and single term index
    SortedIndex empty;
    check("empty index builds", sorted_build(&empty, NULL, NULL, 0) == 0);
    check("lookup in empty index -> NULL", sorted_lookup(&empty, "x") == NULL);
    sorted_free(&empty);

    const char *one_w[] = {"solo", "solo", "solo"};
    int one_d[] = {0, 0, 1};
    SortedIndex one;
    sorted_build(&one, one_w, one_d, 3);
    const SortedTerm *t = sorted_lookup(&one, "solo");
    check("single term: 2 postings (doc0 freq2, doc1 freq1)", t != NULL && (*t).doc_count == 2 && one.postings[(*t).first].freq == 2 && one.postings[(*t).first + 1].doc_id == 1 && one.postings[(*t).first + 1].freq == 1);
    check("single term: other word -> NULL", sorted_lookup(&one, "other") == NULL);
    sorted_free(&one);

    sorted_free(&si);
    index_free(&idx);
    free(words);
    free(docs);
}

int main(void) {
    printf("--- MAP@K and NDCG@K ---\n");
    test_metrics();
    printf("\n--- sorted-array index vs hash index ---\n");
    test_sorted_vs_hash();
    if (failures == 0) {
        printf("\nALL TESTS PASSED\n");
        return 0;
    }
    printf("\nSOME TESTS FAILED\n");
    return 1;
}
