// Test harness for the tokenizer, analyzer, linear scan, indexer and index save/load.
// This is the permanent test program, separate from the menu in main.c.
// Build it with `make test` and run it as ./search_test
// The default list file names below are hard-coded on purpose, for testing only.

#include <string.h>
#include "common.h"
#include "indexer.h"
#include "analyzer.h"

#define CHECK_FILE "index_check.tmp"

// the Index holds 10007 bucket pointers, too big to keep on the stack
static Index idx;
static Index loaded;

static void test(const char *text)
{
    const char *p = text;
    char word[MAX_WORD_LEN];

    printf("\"%s\" ->", text);
    while (next_token(&p, word)) {
        printf(" [%s]", word);
    }
    printf("\n");
}

// same text through the analyzer: next_token, then stopwords and stemming
static void test_analyzer(const Analyzer *a, const char *text)
{
    Tokenizer t;
    char term[MAX_WORD_LEN];

    tokenizer_init(&t, text, strlen(text));
    printf("\"%s\" ->", text);
    while (analyzer_next(a, &t, term, NULL, NULL, NULL)) {
        printf(" [%s]", term);
    }
    printf("\n");
}

// runs the linear scan for one query and prints the scores
// only prints every document for small collections
static void test_linear(const Document *docs, int count, const char *query)
{
    int *scores = malloc((size_t)count * sizeof(int));
    if (scores == NULL) {
        printf("FAIL: out of memory for linear scan scores\n");
        return;
    }

    int n = linear_scan(docs, count, query, scores);

    long total = 0;
    int matching = 0;
    for (int i = 0; i < count; i++) {
        total += scores[i];
        if (scores[i] > 0) {
            matching++;
        }
    }

    printf("Linear scan \"%s\" (%d query word(s)): %d docs match, %ld total hits\n",
           query, n, matching, total);

    if (count <= 10) {
        for (int i = 0; i < count; i++) {
            printf("  %s -> %d\n", docs[i].path, scores[i]);
        }
    }

    free(scores);
}

// checks that two queries give exactly the same scores for every document
// returns 1 if they match
static int linear_same(const Document *docs, int count, const char *q1, const char *q2)
{
    int *a = malloc((size_t)count * sizeof(int));
    int *b = malloc((size_t)count * sizeof(int));
    int same = 1;

    if (a == NULL || b == NULL) {
        free(a);
        free(b);
        return 0;
    }

    linear_scan(docs, count, q1, a);
    linear_scan(docs, count, q2, b);

    for (int i = 0; i < count; i++) {
        if (a[i] != b[i]) {
            same = 0;
            break;
        }
    }

    free(a);
    free(b);
    return same;
}

static void check_distance(const char *a, const char *b, int max, int expected, int *ok)
{
    int d = edit_distance_bounded(a, b, max);
    printf("  dist(\"%s\", \"%s\", max %d) = %d %s\n", a, b, max, d,
           d == expected ? "" : "  <-- FAIL");
    if (d != expected) {
        *ok = 0;
    }
}

static void test_fuzzy(const Index *index, const char *word)
{
    FuzzyMatch matches[MAX_FUZZY_MATCHES];
    int n = fuzzy_terms(index, word, MAX_FUZZY_DIST, matches, MAX_FUZZY_MATCHES);
    printf("Fuzzy \"%s\": %d match(es)", word, n);
    for (int i = 0; i < n && i < 8; i++) {
        printf(" %s(%d, %d docs)", matches[i].word, matches[i].dist, matches[i].doc_count);
    }
    printf("\n");
}

static void test_prefix(const Index *index, const char *prefix)
{
    FuzzyMatch matches[MAX_FUZZY_MATCHES];
    int n = prefix_terms(index, prefix, matches, MAX_FUZZY_MATCHES);
    if (n < 0) {
        printf("Prefix \"%s*\": too short\n", prefix);
        return;
    }
    printf("Prefix \"%s*\": %d match(es)", prefix, n);
    for (int i = 0; i < n && i < 8; i++) {
        printf(" %s(%d docs)", matches[i].word, matches[i].doc_count);
    }
    printf("\n");
}

static void test_phrase(const Index *index, const char *phrase, int *ok)
{
    int total_docs = index->num_docs;
    if (total_docs == 0) {
        return;
    }

    int *scores = malloc((size_t)total_docs * sizeof(int));
    if (scores == NULL) {
        return;
    }

    int checked = 0;
    int matched = phrase_search(index, phrase, scores, &checked);
    if (matched < 0) {
        printf("Phrase \"%s\": not a phrase (needs 2 to %d words)\n", phrase, MAX_PHRASE_WORDS);
        free(scores);
        return;
    }

    // brute force: check every document directly, with no index filter
    char words[MAX_PHRASE_WORDS][MAX_WORD_LEN];
    const char *p = phrase;
    int n = 0;
    while (n < MAX_PHRASE_WORDS && next_token(&p, words[n])) {
        n++;
    }

    long occurrences = 0;
    int mismatches = 0;
    for (int d = 0; d < total_docs; d++) {
        int direct = phrase_count_in_file(index->docs[d].path, words, n);
        if (direct != scores[d]) {
            mismatches++;
        }
        occurrences += scores[d];
    }

    printf("Phrase \"%s\": %d docs match, %ld occurrences, read %d of %d docs%s\n",
           phrase, matched, occurrences, checked, total_docs,
           mismatches ? "  <-- FAIL" : "");
    if (mismatches) {
        *ok = 0;
    }
    free(scores);
}

// loads one list of files, indexes it, runs the linear scan tests,
// then saves and reloads the index
// returns 0 if everything worked
static int run_collection(const char *list_path)
{
    int count = 0;
    int ok = 1;

    printf("\n== %s ==\n", list_path);
    Document *docs = load_collection(list_path, &count);
    if (docs == NULL) {
        return 1;
    }

    index_init(&idx);
    index_init(&loaded);

    if (build_index(&idx, docs, count) < 0) {
        ok = 0;
    }

// only print every document for small collections
    if (count <= 10) {
        for (int i = 0; i < count; i++) {
            printf("  %s: %d total terms, %d unique\n",
                   docs[i].path, docs[i].total_terms, docs[i].unique_terms);
        }
    }
    printf("Indexed %d documents: %ld total terms, %d unique terms, %d postings\n",
           idx.num_docs, index_total_terms(&idx), idx.unique_terms, idx.posting_count);

// linear scan: the slow baseline with no index
    test_linear(docs, count, "the");
    test_linear(docs, count, "boundary layer");

    if (!linear_same(docs, count, "the", "the the")) {
        printf("FAIL: repeated query word changed the scores\n");
        ok = 0;
    }
    if (!linear_same(docs, count, "the", "THE")) {
        printf("FAIL: uppercase query gave different scores\n");
        ok = 0;
    }

    int empty_scores[1];
    if (count > 0 && linear_scan(docs, 1, "!!!", empty_scores) != 0) {
        printf("FAIL: query with no words should have 0 query words\n");
        ok = 0;
    }

    test_fuzzy(&idx, "boundry");
    test_fuzzy(&idx, "presure");
    test_fuzzy(&idx, "zzzzzz");
    test_prefix(&idx, "comput");
    test_prefix(&idx, "boundar");
    test_prefix(&idx, "zzz");
    test_prefix(&idx, "a");
    test_phrase(&idx, "boundary layer", &ok);
    test_phrase(&idx, "layer boundary", &ok);
    test_phrase(&idx, "heat transfer", &ok);
    test_phrase(&idx, "boundary zzzz", &ok);
    test_phrase(&idx, "boundary", &ok);

    if (!index_check_frequency_sum(&idx)) {
        printf("FAIL: frequencies do not add up to the total terms\n");
        ok = 0;
    }

// save, load it back and compare
    if (ok && (index_save(&idx, CHECK_FILE) != 0 || index_load(&loaded, CHECK_FILE) != 0)) {
        printf("FAIL: index save/load\n");
        ok = 0;
    }
    if (ok && (loaded.num_docs != idx.num_docs ||
               loaded.unique_terms != idx.unique_terms ||
               loaded.posting_count != idx.posting_count ||
               index_total_terms(&loaded) != index_total_terms(&idx))) {
        printf("FAIL: loaded index is different from the saved one\n");
        ok = 0;
    }
    if (ok) {
        printf("Index save -> load OK\n");
    }
    remove(CHECK_FILE);

    index_free(&idx);
    index_free(&loaded);
    free(docs);
    return ok ? 0 : 1;
}

int main(int argc, char *argv[])
{
    int failed = 0;




// usage: ./search_test              tokenizer tests, then the default lists below
//        ./search_test <list> ...   tokenizer tests, then each list of file paths given
    printf("== tokenizer ==\n");
    test("Hello, World!");
    test("renewable-energy");
    test("   ");
    test("");
    test("don't");
    test("word");
    test("Solar power, widely-used!");

    printf("\n== analyzer (stopwords + stemming) ==\n");
    Analyzer a;
    analyzer_init(&a, 1, 1, "data/stopwords.txt");
    test_analyzer(&a, "Solar power, widely-used!");
    test_analyzer(&a, "The connections are connected");
    analyzer_free(&a);

    for (int i = 1; i < argc; i++) {
        failed += run_collection(argv[i]);
    }


    printf("\n== edit distance ==\n");
    int dist_ok = 1;
    check_distance("serch", "search", 2, 1, &dist_ok);   // insert
    check_distance("energi", "energy", 2, 1, &dist_ok);  // replace
    check_distance("cat", "cart", 2, 1, &dist_ok);
    check_distance("same", "same", 2, 0, &dist_ok);
    check_distance("ab", "ba", 2, 2, &dist_ok);          // a swap counts as 2
    check_distance("kitten", "sitting", 2, 3, &dist_ok); // real answer 3, so "too far"
    check_distance("cat", "catastrophe", 2, 3, &dist_ok);// rejected by length
    check_distance("", "ab", 2, 2, &dist_ok);
    if (!dist_ok) {
        failed++;
    }
// no lists given: use the default ones that exist on this machine
    if (argc == 1) {
        const char *defaults[] = { "files_sample.txt", "files_cran.txt" };
        for (int i = 0; i < 2; i++) {
            FILE *fp = fopen(defaults[i], "r");
            if (fp == NULL) {
                printf("\n(no %s here, skipped)\n", defaults[i]);
                continue;
            }
            fclose(fp);
            failed += run_collection(defaults[i]);
        }
    }
    return failed ? 1 : 0;
}