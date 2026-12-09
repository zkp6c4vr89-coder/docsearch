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
// prints one PASS/FAIL line and clears *ok on a failure
static void expect(const char *name, int pass, int *ok)
{
    printf("  %-62s %s\n", name, pass ? "PASS" : "FAIL");
    if (!pass) {
        *ok = 0;
    }
}

// the query must be refused, with a message containing want
static void expect_query_error(const Index *index, const char *query, const char *want, int *ok)
{
    static QueryPlan plan;
    int out[MAX_K];
    int n = run_query(index, query, 0, 10, out, &plan);
    char name[160];
    snprintf(name, sizeof name, "query [%s] -> \"%s\"", query, want);
    expect(name, n == -1 && strstr(plan.error, want) != NULL, ok);
}

// 1 if the file has a word starting with prefix
static int file_has_prefix_word(const char *path, const char *prefix)
{
    char *text = read_whole_file(path, NULL);
    if (text == NULL) {
        return 0;
    }
    const char *p = text;
    char w[MAX_WORD_LEN];
    int found = 0;
    while (!found && next_token(&p, w)) {
        found = (strncmp(w, prefix, strlen(prefix)) == 0);
    }
    free(text);
    return found;
}

// the set of documents the indexed search returns for word must equal the set where
// linear_scan (which re-reads every file) counts the word at least once
static void linear_vs_indexed(const Index *index, const Document *docs, int count,
                              const char *word, int *ok)
{
    int *ids = malloc((size_t)count * sizeof(int));
    int *lin = malloc((size_t)count * sizeof(int));
    unsigned char *in_search = calloc((size_t)count, 1);
    if (ids == NULL || lin == NULL || in_search == NULL) {
        free(ids);
        free(lin);
        free(in_search);
        expect("linear vs indexed: out of memory", 0, ok);
        return;
    }
    int n = placeholder_search(index, word, count, ids);   // K = every document
    for (int i = 0; i < n; i++) {
        in_search[ids[i]] = 1;
    }
    linear_scan(docs, count, word, lin);

    int linear_docs = 0, differ = 0;
    for (int d = 0; d < count; d++) {
        if (lin[d] > 0) {
            linear_docs++;
        }
        if ((lin[d] > 0) != (in_search[d] != 0)) {
            differ++;
        }
    }
    char name[160];
    snprintf(name, sizeof name, "linear vs indexed \"%s\": search %d docs, linear %d docs",
             word, n, linear_docs);
    expect(name, differ == 0 && n == linear_docs, ok);
    free(ids);
    free(lin);
    free(in_search);
}

// query parsing, fuzzy fallback, phrases, prefixes, linear vs indexed, evaluation
static void test_search_features(const Index *index, const Document *docs, int count,
                                 const char *list_path, int *ok)
{
    static QueryPlan plan;
    int is_cran = (strstr(list_path, "cran") != NULL && count == 1400);

    printf("Search features:\n");
    expect_query_error(index, "\"boundary layer", "Unclosed quote", ok);
    expect_query_error(index, "", "Empty query", ok);
    expect_query_error(index, "   ", "Empty query", ok);
    expect_query_error(index, "!!!", "Empty query", ok);
    expect_query_error(index, "*", "needs letters", ok);
    expect_query_error(index, "heat *", "needs letters", ok);
    expect_query_error(index, "a*", "too short", ok);
    expect_query_error(index, "\"\"", "Empty quotes", ok);
    expect_query_error(index, "\"a b c d e f g h i\"", "at most", ok);

    int *out = malloc((size_t)count * sizeof(int));
    if (out == NULL) {
        expect("out of memory", 0, ok);
        return;
    }

    // a mixed query is split into a phrase and a prefix
    int n = run_query(index, "\"boundary layer\" heat*", 0, count, out, &plan);
    int has_heat = 0;
    for (int i = 0; i < plan.n_terms; i++) {
        if (strncmp(plan.terms[i], "heat", 4) == 0) {
            has_heat = 1;
        }
    }
    // the small sample has no heat... words, so only Cranfield checks the prefix part
    expect("mixed [\"boundary layer\" heat*]: 1 phrase + heat... words",
           n >= 0 && plan.n_phrases == 1 && strcmp(plan.phrases[0], "boundary layer") == 0 &&
           (has_heat || !is_cran), ok);

    if (!is_cran) {
        free(out);
        return;
    }

    // every phrase result really contains the phrase
    char words[2][MAX_WORD_LEN] = { "boundary", "layer" };
    n = run_query(index, "\"boundary layer\"", 0, count, out, &plan);
    int confirmed = 0;
    for (int i = 0; i < n; i++) {
        if (phrase_count_in_file(index->docs[out[i]].path, words, 2) > 0) {
            confirmed++;
        }
    }
    char name[160];
    snprintf(name, sizeof name, "\"boundary layer\": all %d results confirmed by phrase_count_in_file", n);
    expect(name, n > 0 && confirmed == n, ok);

    // every prefix result has a comput... word
    n = run_query(index, "comput*", 0, count, out, &plan);
    int with_prefix = 0;
    for (int i = 0; i < n; i++) {
        if (file_has_prefix_word(index->docs[out[i]].path, "comput")) {
            with_prefix++;
        }
    }
    snprintf(name, sizeof name, "comput*: all %d results contain a comput... word", n);
    expect(name, n > 0 && with_prefix == n, ok);

    // a misspelt word is replaced by its closest match, and the user is told
    n = run_query(index, "boundry", 0, 10, out, &plan);
    expect("boundry -> No exact match for \"boundry\", using \"boundary\"",
           n > 0 && strstr(plan.notes, "No exact match for \"boundry\", using \"boundary\"") != NULL, ok);

    printf("Linear vs indexed:\n");
    linear_vs_indexed(index, docs, count, "boundary", ok);
    linear_vs_indexed(index, docs, count, "pressure", ok);
    linear_vs_indexed(index, docs, count, "heat", ok);

    // evaluation: MRR well above 0 shows the query numbers line up with the qrels
    const char *qfile = "data/cranfield/raw/cran.qry.xml";
    const char *rfile = "data/cranfield/raw/cranqrel.trec.txt";
    QrelList qrels = { NULL, 0 };
    qrels_load(&qrels, rfile);
    EvalResult r;
    int rc = (qrels.count > 0) ? evaluate_corpus(index, qfile, &qrels, 10, &r) : -1;
    printf("Evaluation:\n");
    if (rc == 0) {
        printf("  %d queries judged: P@10 %.4f, R@10 %.4f, MRR %.4f, MAP %.4f, NDCG %.4f\n",
               r.judged, r.precision, r.recall, r.mrr, r.map, r.ndcg);
    }
    expect("evaluation on Cranfield runs and MRR > 0.3", rc == 0 && r.mrr > 0.3, ok);
    qrels_free(&qrels);
    free(out);
}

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
    test_search_features(&idx, docs, count, list_path, &ok);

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