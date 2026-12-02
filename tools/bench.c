// Benchmark: runs every Cranfield query through each search mode, times it,
// and scores the results against the qrels. Writes bench_results.csv.
// usage: ./bench <list file> <cran.qry.xml> <cranqrel.trec.txt>
// Ranking here is a simple TF-IDF stand-in until C's search is ready.

#include <string.h>
#include <math.h>
#include <time.h>
#include "common.h"

#define K            10    // results looked at per query
#define REPEATS      20    // runs per query for the fast modes, then averaged
#define PREFIX_KEEP  5     // prefix mode keeps this many letters of long words
#define MAX_TERMS    256   // words a query can expand into
#define MAX_QUERIES  256
#define QUERY_LEN    1024

enum { MODE_EXACT, MODE_FUZZY_FALLBACK, MODE_FUZZY_ALL, MODE_PREFIX,
       MODE_PHRASE, MODE_LINEAR, NUM_MODES };

static const char *mode_names[NUM_MODES] = {
    "exact", "fuzzy_fallback", "fuzzy_all", "prefix", "phrase", "linear_scan"
};

typedef struct {
    int  num;
    char text[QUERY_LEN];
} Query;

static Index idx;
static Query queries[MAX_QUERIES];
static char  terms[MAX_TERMS][MAX_WORD_LEN];

// CPU time in milliseconds
static double now_ms(void)
{
    return 1000.0 * (double)clock() / CLOCKS_PER_SEC;
}

// reads <num> and <title> pairs from the TREC query file. Returns how many.
static int load_queries(const char *path)
{
    char *xml = read_whole_file(path, NULL);
    if (xml == NULL) {
        return 0;
    }

    int n = 0;
    char *p = xml;
    while (n < MAX_QUERIES && (p = strstr(p, "<num>")) != NULL) {
        p += strlen("<num>");
        // Cranfield's <num> values have gaps (up to 365); the qrels number
        // queries 1-225 by position, so use the position, not <num>
        queries[n].num = n + 1;

        char *start = strstr(p, "<title>");
        char *end = (start != NULL) ? strstr(start, "</title>") : NULL;
        if (start == NULL || end == NULL) {
            break;
        }
        start += strlen("<title>");

        size_t len = (size_t)(end - start);
        if (len >= QUERY_LEN) {
            len = QUERY_LEN - 1;
        }
        memcpy(queries[n].text, start, len);
        queries[n].text[len] = '\0';
        n++;
        p = end;
    }

    free(xml);
    return n;
}

// adds w to terms[] unless it's already there. Returns the new count.
static int add_term(int n, const char *w)
{
    for (int i = 0; i < n; i++) {
        if (strcmp(terms[i], w) == 0) {
            return n;
        }
    }
    if (n == MAX_TERMS) {
        return n;
    }
    strcpy(terms[n], w);
    return n + 1;
}

// expands a query into index words according to the mode. Returns how many.
static int expand_query(const char *query, int mode)
{
    FuzzyMatch m[MAX_FUZZY_MATCHES];
    const char *p = query;
    char w[MAX_WORD_LEN];
    int n = 0;

    while (next_token(&p, w)) {
        int in_index = (index_lookup(&idx, w) != NULL);

        if (mode == MODE_EXACT || (mode == MODE_FUZZY_FALLBACK && in_index)) {
            n = add_term(n, w);
        } else if (mode == MODE_FUZZY_FALLBACK || mode == MODE_FUZZY_ALL) {
            int k = fuzzy_terms(&idx, w, MAX_FUZZY_DIST, m, MAX_FUZZY_MATCHES);
            for (int i = 0; i < k; i++) {
                n = add_term(n, m[i].word);
            }
        } else if (mode == MODE_PREFIX) {
            if (strlen(w) > PREFIX_KEEP) {
                char prefix[PREFIX_KEEP + 1];
                memcpy(prefix, w, PREFIX_KEEP);
                prefix[PREFIX_KEEP] = '\0';
                int k = prefix_terms(&idx, prefix, m, MAX_FUZZY_MATCHES);
                for (int i = 0; i < k; i++) {
                    n = add_term(n, m[i].word);
                }
            } else {
                n = add_term(n, w);
            }
        }
    }
    return n;
}

// TF-IDF: each matching word adds freq * log(total docs / docs with the word)
static void score_terms(int n, double *scores)
{
    for (int d = 0; d < idx.num_docs; d++) {
        scores[d] = 0.0;
    }
    for (int i = 0; i < n; i++) {
        Term *t = index_lookup(&idx, terms[i]);
        if (t == NULL || t->doc_count == 0) {
            continue;
        }
        double idf = log((double)idx.num_docs / t->doc_count);
        for (Posting *p = t->first; p != NULL; p = p->next) {
            scores[p->doc_id] += p->freq * idf;
        }
    }
}

// picks the K highest-scoring documents (ties: lower ID first). Returns how many.
static int top_k(const double *scores, int *out)
{
    int n = 0;
    for (int r = 0; r < K; r++) {
        int best = -1;
        for (int d = 0; d < idx.num_docs; d++) {
            if (scores[d] <= 0.0) {
                continue;
            }
            int taken = 0;
            for (int j = 0; j < n; j++) {
                if (out[j] == d) {
                    taken = 1;
                    break;
                }
            }
            if (!taken && (best < 0 || scores[d] > scores[best])) {
                best = d;
            }
        }
        if (best < 0) {
            break;
        }
        out[n++] = best;
    }
    return n;
}

// the query's first two words as a phrase, or "" if it has fewer
static void first_two_words(const char *query, char *out, size_t size)
{
    const char *p = query;
    char a[MAX_WORD_LEN];
    char b[MAX_WORD_LEN];
    out[0] = '\0';
    if (next_token(&p, a) && next_token(&p, b)) {
        snprintf(out, size, "%s %s", a, b);
    }
}

int main(int argc, char *argv[])
{
    if (argc != 4) {
        fprintf(stderr, "Usage: %s <list file> <cran.qry.xml> <cranqrel.trec.txt>\n", argv[0]);
        return 1;
    }

    int count = 0;
    Document *docs = load_collection(argv[1], &count);
    if (docs == NULL) {
        return 1;
    }
    if (count == 0) {
        fprintf(stderr, "Error: no documents loaded from %s\n", argv[1]);
        free(docs);
        return 1;
    }

    index_init(&idx);
    double t0 = now_ms();
    if (build_index(&idx, docs, count) < 0) {
        fprintf(stderr, "Error: could not build the index\n");
        return 1;
    }
    printf("Index built in %.1f ms\n", now_ms() - t0);

    int nq = load_queries(argv[2]);
    QrelList qrels = { NULL, 0 };
    qrels_load(&qrels, argv[3]);
    if (nq == 0 || qrels.count == 0) {
        fprintf(stderr, "Error: no queries (%d) or no qrels (%d) loaded\n", nq, qrels.count);
        return 1;
    }
    printf("%d queries, %d judgements\n\n", nq, qrels.count);

    // Cranfield doc number of each document, from its file name (0067.txt -> 67)
    int *docno = malloc((size_t)count * sizeof(int));
    double *scores = malloc((size_t)count * sizeof(double));
    int *iscores = malloc((size_t)count * sizeof(int));
    int *relevant = malloc((size_t)count * sizeof(int));
    if (docno == NULL || scores == NULL || iscores == NULL || relevant == NULL) {
        fprintf(stderr, "Error: out of memory\n");
        return 1;
    }
    for (int d = 0; d < count; d++) {
        docno[d] = (int)strtol(path_basename(idx.docs[d].path), NULL, 10);
    }

    FILE *csv = fopen("bench_results.csv", "w");
    if (csv == NULL) {
        fprintf(stderr, "Error: cannot write bench_results.csv\n");
        return 1;
    }
    fprintf(csv, "mode,queries,avg_terms,avg_ms,max_ms,queries_per_sec,"
                 "mean_p_at_10,mean_r_at_10,mrr,avg_files_read\n");
    printf("%-15s %9s %9s %9s %9s %7s %7s %7s %9s\n",
           "mode", "terms", "avg ms", "max ms", "q/sec", "P@10", "R@10", "MRR", "files");

    for (int mode = 0; mode < NUM_MODES; mode++) {
        int reps = (mode == MODE_LINEAR) ? 1 : REPEATS;
        int ranked = (mode < MODE_PHRASE);
        double total_ms = 0.0, max_ms = 0.0, sum_p = 0.0, sum_r = 0.0, sum_rr = 0.0;
        long sum_terms = 0, sum_read = 0;
        int judged = 0;

        for (int q = 0; q < nq; q++) {
            int results[K];
            int nres = 0, nterms = 0, read = 0;
            char phrase[2 * MAX_WORD_LEN + 2];
            first_two_words(queries[q].text, phrase, sizeof phrase);

            double start = now_ms();
            for (int r = 0; r < reps; r++) {
                if (mode == MODE_LINEAR) {
                    linear_scan(docs, count, queries[q].text, iscores);
                } else if (mode == MODE_PHRASE) {
                    if (phrase[0] != '\0') {
                        phrase_search(&idx, phrase, iscores, &read);
                    }
                } else {
                    nterms = expand_query(queries[q].text, mode);
                    score_terms(nterms, scores);
                    nres = top_k(scores, results);
                }
            }
            double ms = (now_ms() - start) / reps;
            total_ms += ms;
            if (ms > max_ms) {
                max_ms = ms;
            }

            if (ranked) {
                sum_terms += nterms;
                int found[K];
                for (int j = 0; j < nres; j++) {
                    found[j] = docno[results[j]];
                }
                int nrel = qrels_relevant_docs(&qrels, queries[q].num, relevant, count);
                if (nrel > 0) {
                    judged++;
                    sum_p  += precision_at_k(found, nres, K, relevant, nrel);
                    sum_r  += recall_at_k(found, nres, K, relevant, nrel);
                    sum_rr += reciprocal_rank(found, nres, relevant, nrel);
                }
            }
            if (mode == MODE_PHRASE) {
                sum_read += read;
            }
        }

        double avg_ms = total_ms / nq;
        double qps = (avg_ms > 0.0) ? 1000.0 / avg_ms : 0.0;

        if (ranked && judged > 0) {
            printf("%-15s %9.1f %9.3f %9.3f %9.0f %7.3f %7.3f %7.3f %9s\n",
                   mode_names[mode], (double)sum_terms / nq, avg_ms, max_ms, qps,
                   sum_p / judged, sum_r / judged, sum_rr / judged, "-");
            fprintf(csv, "%s,%d,%.1f,%.4f,%.4f,%.0f,%.4f,%.4f,%.4f,\n",
                    mode_names[mode], nq, (double)sum_terms / nq, avg_ms, max_ms, qps,
                    sum_p / judged, sum_r / judged, sum_rr / judged);
        } else {
            char files[32] = "-";
            if (mode == MODE_PHRASE) {
                snprintf(files, sizeof files, "%.1f", (double)sum_read / nq);
            }
            printf("%-15s %9s %9.3f %9.3f %9.0f %7s %7s %7s %9s\n",
                   mode_names[mode], "-", avg_ms, max_ms, qps, "-", "-", "-", files);
            fprintf(csv, "%s,%d,,%.4f,%.4f,%.0f,,,,%s\n",
                    mode_names[mode], nq, avg_ms, max_ms, qps,
                    (mode == MODE_PHRASE) ? files : "");
        }
    }

    fclose(csv);
    printf("\nWrote bench_results.csv\n");

    free(docno);
    free(scores);
    free(iscores);
    free(relevant);
    qrels_free(&qrels);
    index_free(&idx);
    free(docs);
    return 0;
}
