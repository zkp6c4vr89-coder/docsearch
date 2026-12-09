// Benchmark: runs every query through each search mode and times it. With a qrels file it also
// scores the top 10 against the judgements. Writes bench_results.csv.
// usage: ./bench <list file> <cran.qry.xml> <cranqrel.trec.txt>   timing + precision
//        ./bench <list file> <query file>                         timing only (one query per line)
// Ranking is the shared TF-IDF search (search.c), the same as the menu and the evaluation.

#include <string.h>
#include <time.h>
#include "common.h"

#define K            10    // results looked at per query
#define REPEATS      20    // runs per query for the fast modes, then averaged
#define PREFIX_KEEP  5     // prefix mode keeps this many letters of long words
#define MAX_TERMS    256   // words a query can expand into

enum { MODE_EXACT, MODE_FUZZY_FALLBACK, MODE_FUZZY_ALL, MODE_PREFIX,
       MODE_PHRASE, MODE_LINEAR, NUM_MODES };

static const char *mode_names[NUM_MODES] = {
    "exact", "fuzzy_fallback", "fuzzy_all", "prefix", "phrase", "linear_scan"
};

static Index idx;
static QueryText *queries = NULL;   // from load_queries, numbered by position
static char  terms[MAX_TERMS][MAX_WORD_LEN];
static double weights[MAX_TERMS];   // exact 1, fuzzy 1/(1 + distance), prefix 1, as in the menu search
static int    groups[MAX_TERMS];    // which typed word each term came from (best variant per word counts)

// CPU time in milliseconds
static double now_ms(void)
{
    return 1000.0 * (double)clock() / CLOCKS_PER_SEC;
}

// adds w to terms[] with its weight and group unless it's already there (then it keeps its first
// group and the larger weight). Returns the new count.
static int add_term(int n, const char *w, double weight, int group)
{
    for (int i = 0; i < n; i++) {
        if (strcmp(terms[i], w) == 0) {
            if (weight > weights[i]) {
                weights[i] = weight;
            }
            return n;
        }
    }
    if (n == MAX_TERMS) {
        return n;
    }
    strcpy(terms[n], w);
    weights[n] = weight;
    groups[n] = group;
    return n + 1;
}

// expands a query into index words according to the mode. Returns how many.
static int expand_query(const char *query, int mode)
{
    FuzzyMatch m[MAX_FUZZY_MATCHES];
    const char *p = query;
    char w[MAX_WORD_LEN];
    int n = 0;
    int g = -1;   // index of the typed word

    while (next_token(&p, w)) {
        g++;
        int in_index = (index_lookup(&idx, w) != NULL);

        if (mode == MODE_EXACT || (mode == MODE_FUZZY_FALLBACK && in_index)) {
            n = add_term(n, w, 1.0, g);
        } else if (mode == MODE_FUZZY_FALLBACK || mode == MODE_FUZZY_ALL) {
            int k = fuzzy_terms(&idx, w, MAX_FUZZY_DIST, m, MAX_FUZZY_MATCHES);
            for (int i = 0; i < k; i++) {
                n = add_term(n, m[i].word, 1.0 / (1.0 + m[i].dist), g);
            }
        } else if (mode == MODE_PREFIX) {
            if (strlen(w) > PREFIX_KEEP) {
                char prefix[PREFIX_KEEP + 1];
                memcpy(prefix, w, PREFIX_KEEP);
                prefix[PREFIX_KEEP] = '\0';
                int k = prefix_terms(&idx, prefix, m, MAX_FUZZY_MATCHES);
                for (int i = 0; i < k; i++) {
                    n = add_term(n, m[i].word, 1.0, g);
                }
            } else {
                n = add_term(n, w, 1.0, g);
            }
        }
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
    if (argc != 3 && argc != 4) {
        fprintf(stderr, "Usage: %s <list file> <cran.qry.xml> <cranqrel.trec.txt>\n", argv[0]);
        fprintf(stderr, "       %s <list file> <query file, one query per line>   (timing only)\n", argv[0]);
        return 1;
    }
    int has_qrels = (argc == 4);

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
    printf("Index built in %.1f ms (%d documents, %d unique terms, %d postings)\n",
           now_ms() - t0, idx.num_docs, idx.unique_terms, idx.posting_count);
    print_memory_estimate(stdout, &idx);

    int nq = load_queries(argv[2], &queries);
    if (nq <= 0) {
        fprintf(stderr, "Error: no queries loaded from %s\n", argv[2]);
        return 1;
    }
    QrelList qrels = { NULL, 0 };
    if (has_qrels) {
        qrels_load(&qrels, argv[3]);
        if (qrels.count == 0) {
            fprintf(stderr, "Error: no judgements loaded from %s\n", argv[3]);
            return 1;
        }
        printf("%d queries, %d judgements\n\n", nq, qrels.count);
    } else {
        printf("%d queries, no judgements: timing only\n\n", nq);
    }

    // Cranfield doc number of each document, from its file name (0067.txt -> 67)
    int *docno = malloc((size_t)count * sizeof(int));
    int *iscores = malloc((size_t)count * sizeof(int));
    int *relevant = malloc((size_t)count * sizeof(int));
    if (docno == NULL || iscores == NULL || relevant == NULL) {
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
                 "mean_p_at_10,mean_r_at_10,mrr,map_at_10,ndcg_at_10,avg_files_read\n");
    printf("%-15s %9s %9s %9s %9s %7s %7s %7s %7s %7s %9s\n",
           "mode", "terms", "avg ms", "max ms", "q/sec", "P@10", "R@10", "MRR", "MAP", "NDCG", "files");

    for (int mode = 0; mode < NUM_MODES; mode++) {
        int reps = (mode == MODE_LINEAR) ? 1 : REPEATS;
        int ranked = (mode < MODE_PHRASE);
        double total_ms = 0.0, max_ms = 0.0, sum_p = 0.0, sum_r = 0.0, sum_rr = 0.0;
        double sum_ap = 0.0, sum_ndcg = 0.0;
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
                    nres = search_terms(&idx, terms, weights, groups, nterms, K, results);
                }
            }
            double ms = (now_ms() - start) / reps;
            total_ms += ms;
            if (ms > max_ms) {
                max_ms = ms;
            }

            if (ranked) {
                sum_terms += nterms;
            }
            if (ranked && has_qrels) {
                int found[K];
                for (int j = 0; j < nres; j++) {
                    found[j] = docno[results[j]];
                }
                int nrel = qrels_relevant_docs(&qrels, q + 1, relevant, count);
                if (nrel > 0) {
                    judged++;
                    sum_p  += precision_at_k(found, nres, K, relevant, nrel);
                    sum_r  += recall_at_k(found, nres, K, relevant, nrel);
                    sum_rr += reciprocal_rank(found, nres, relevant, nrel);
                    sum_ap += average_precision_at_k(found, nres, K, relevant, nrel);
                    sum_ndcg += ndcg_at_k(found, nres, K, relevant, nrel);
                }
            }
            if (mode == MODE_PHRASE) {
                sum_read += read;
            }
        }

        double avg_ms = total_ms / nq;
        double qps = (avg_ms > 0.0) ? 1000.0 / avg_ms : 0.0;

        if (ranked && judged == 0) {
            // no judgements: the terms and timings, with the precision columns left empty
            printf("%-15s %9.1f %9.3f %9.3f %9.0f %7s %7s %7s %7s %7s %9s\n",
                   mode_names[mode], (double)sum_terms / nq, avg_ms, max_ms, qps,
                   "-", "-", "-", "-", "-", "-");
            fprintf(csv, "%s,%d,%.1f,%.4f,%.4f,%.0f,,,,,,\n",
                    mode_names[mode], nq, (double)sum_terms / nq, avg_ms, max_ms, qps);
        } else if (ranked) {
            printf("%-15s %9.1f %9.3f %9.3f %9.0f %7.3f %7.3f %7.3f %7.3f %7.3f %9s\n",
                   mode_names[mode], (double)sum_terms / nq, avg_ms, max_ms, qps,
                   sum_p / judged, sum_r / judged, sum_rr / judged,
                   sum_ap / judged, sum_ndcg / judged, "-");
            fprintf(csv, "%s,%d,%.1f,%.4f,%.4f,%.0f,%.4f,%.4f,%.4f,%.4f,%.4f,\n",
                    mode_names[mode], nq, (double)sum_terms / nq, avg_ms, max_ms, qps,
                    sum_p / judged, sum_r / judged, sum_rr / judged,
                    sum_ap / judged, sum_ndcg / judged);
        } else {
            char files[32] = "-";
            if (mode == MODE_PHRASE) {
                snprintf(files, sizeof files, "%.1f", (double)sum_read / nq);
            }
            printf("%-15s %9s %9.3f %9.3f %9.0f %7s %7s %7s %7s %7s %9s\n",
                   mode_names[mode], "-", avg_ms, max_ms, qps, "-", "-", "-", "-", "-", files);
            fprintf(csv, "%s,%d,,%.4f,%.4f,%.0f,,,,,,%s\n",
                    mode_names[mode], nq, avg_ms, max_ms, qps,
                    (mode == MODE_PHRASE) ? files : "");
        }
    }

    fclose(csv);
    printf("\nWrote bench_results.csv\n");

    free(docno);
    free(iscores);
    free(relevant);
    qrels_free(&qrels);
    free(queries);
    index_free(&idx);
    free(docs);
    return 0;
}
