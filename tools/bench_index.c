// ADVANCED FEATURE: benchmark for the hash index vs the sorted index (Zoyal Ahmed Khan)

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "common.h"

#define VOCAB_SIZE 30000 // different words that exist
#define MIN_DOC_LEN 100 // each document has 100 to 200 words
#define MAX_DOC_LEN 200
#define MAX_DOCS 10000 // biggest collection
#define N_SIZES 4 // how many collection sizes are tested
#define N_LOOKUPS 200000 // lookups per measurement
#define N_QUERIES 300 // queries per measurement
#define QLEN 1024 // longest query text
#define TOP_K 10 // results asked from the search
#define ROUNDS 3 // every timing is repeated and averaged, so small times are not 0

static char vocab[VOCAB_SIZE][8]; // the words
static double cdf[VOCAB_SIZE]; // cumulative chances so that common words get picked more often
static int word_of_token[MAX_DOCS * MAX_DOC_LEN]; // which word each token is
static int doc_of_token[MAX_DOCS * MAX_DOC_LEN]; // which document each token belongs to
static int doc_start[MAX_DOCS + 1];
static char queries[N_QUERIES][QLEN];
static char missing_text[N_LOOKUPS][8];
static const char *pool[3][VOCAB_SIZE]; // the words split into rare, medium and common
static const char *all_words[VOCAB_SIZE]; // every word in the index
static int pool_count[3];
static double pool_docs_sum[3];
static int all_count;
static long sink = 0; // results are added here so the compiler cannot skip the work
static unsigned int seed = 12345; // start of the random numbers, same every run
static FILE *csv = NULL;

static int sizes[N_SIZES] = {100, 1000, 5000, 10000};
static double build_hash_ms[N_SIZES];
static double build_sorted_ms[N_SIZES];
static double hit_hash_ns[N_SIZES];
static double hit_sorted_ns[N_SIZES];
static double miss_hash_ns[N_SIZES];
static double miss_sorted_ns[N_SIZES];
static double mem_hash[N_SIZES];
static double mem_sorted[N_SIZES];
static int same_answers[N_SIZES];
static int n_terms[N_SIZES];
static int n_postings[N_SIZES];
static long n_tokens[N_SIZES];
static double search_us[N_SIZES];
static double search_qps[N_SIZES];

static double band_us[3]; // one word queries
static double band_qps[3];
static double band_avg_docs[3]; // average number of documents a word in the group appears in
static int lengths[5] = {1, 2, 4, 8, 16};
static double length_us[5]; // longer queries
static double length_qps[5];
static int sel_docs = 0; // collection size used for experiment E

static int random_int(int n) { // random whole number from 0 to n-1
    seed = seed * 1664525u + 1013904223u;
    return (int)((seed / 256) % n);
}

static double random_double(void) { // random number from 0 to 1
    seed = seed * 1664525u + 1013904223u;
    return (seed / 256) / 16777216.0;
}

static void record(const char *experiment, int docs, const char *item, double value, const char *unit) { // writes one line in the csv file
    if (csv != NULL) {
        fprintf(csv, "%s,%d,%s,%.6f,%s\n", experiment, docs, item, value, unit);
    }
}

static void make_vocab(void) { // makes 30000 different 4 letter words
    for (int i = 0; i < VOCAB_SIZE; i++) {
        int number = (i * 7919) % 456976; // 456976 = 26 x 26 x 26 x 26, 7919 mixes the order so the words are not alphabetical
        for (int j = 3; j >= 0; j--) {
            vocab[i][j] = 'a' + number % 26;
            number = number / 26;
        }
        vocab[i][4] = '\0';
    }
    double total = 0;
    for (int i = 0; i < VOCAB_SIZE; i++) {
        total = total + 1.0 / (i + 1);
        cdf[i] = total;
    }
}

static int pick_word(void) { // picks a word number
    double u = random_double() * cdf[VOCAB_SIZE - 1];
    int low = 0;
    int high = VOCAB_SIZE - 1;
    while (low < high) { //bin search 
        int mid = (low + high) / 2;
        if (cdf[mid] < u) {
            low = mid + 1;
        } else {
            high = mid;
        }
    }
    return low;
}

static void make_corpus(int n_docs) { // makes n_docs number of docs of random words
    int n = 0;
    for (int d = 0; d < n_docs; d++) {
        doc_start[d] = n;
        int len = MIN_DOC_LEN + random_int(MAX_DOC_LEN - MIN_DOC_LEN + 1);
        for (int i = 0; i < len; i++) {
            word_of_token[n] = pick_word();
            doc_of_token[n] = d;
            n++;
        }
    }
    doc_start[n_docs] = n;
}

static void fill_hash(Index *idx, int n_docs) { // puts the first n_docs number of docs into a hash index
    index_init(idx);
    for (int d = 0; d < n_docs; d++) {
        int id = index_add_document(idx, "doc");
        for (int t = doc_start[d]; t < doc_start[d + 1]; t++) {
            (*idx).docs[id].total_terms++;
            index_add_term(idx, vocab[word_of_token[t]], id);
        }
    }
}

static double build_hash_time(Index *idx, int n_docs) { // builds the hash index ROUNDS number of times
    double total = 0;
    for (int r = 0; r < ROUNDS; r++) {
        if (r > 0) {
            index_free(idx);
        }
        clock_t start = clock();
        fill_hash(idx, n_docs);
        total = total + (double)(clock() - start) / CLOCKS_PER_SEC;
    }
    return total / ROUNDS * 1000; // avg time in milliseconds
}

static double build_sorted_time(SortedIndex *s, int n_docs) {
    int n = doc_start[n_docs];
    const char **words = malloc(n * sizeof(char *)); // the words as pointers, made before the timer starts
    if (words == NULL) {
        printf("out of memory\n");
        exit(1);
    }
    for (int t = 0; t < n; t++) {
        words[t] = vocab[word_of_token[t]];
    }
    double total = 0;
    for (int r = 0; r < ROUNDS; r++) {
        if (r > 0) {
            sorted_free(s);
        }
        clock_t start = clock();
        int rc = sorted_build(s, words, doc_of_token, n);
        total = total + (double)(clock() - start) / CLOCKS_PER_SEC;
        if (rc != 0) {
            printf("sorted_build failed\n");
            exit(1);
        }
    }
    free(words);
    return total / ROUNDS * 1000;
}

static double time_hash_lookups(const Index *idx, const char **probe, int n, long *checksum) {
    long sum = 0;
    clock_t start = clock();
    for (int r = 0; r < ROUNDS; r++) {
        sum = 0;
        for (int i = 0; i < n; i++) {
            Term *t = index_lookup(idx, probe[i]);
            if (t != NULL) {
                sum = sum + (*t).doc_count;
            }
        }
    }
    double seconds = (double)(clock() - start) / CLOCKS_PER_SEC;
    *checksum = sum;
    return seconds / ROUNDS / n * 1e9;
}

static double time_sorted_lookups(const SortedIndex *s, const char **probe, int n, long *checksum) {
    long sum = 0;
    clock_t start = clock();
    for (int r = 0; r < ROUNDS; r++) {
        sum = 0;
        for (int i = 0; i < n; i++) {
            const SortedTerm *t = sorted_lookup(s, probe[i]);
            if (t != NULL) {
                sum = sum + (*t).doc_count;
            }
        }
    }
    double seconds = (double)(clock() - start) / CLOCKS_PER_SEC;
    *checksum = sum;
    return seconds / ROUNDS / n * 1e9;
}

static void make_queries(const char **words, int n_words, int length) { // makes N_QUERIES number of queries, each with 'length' words picked at random from words
    for (int q = 0; q < N_QUERIES; q++) {
        queries[q][0] = '\0';
        for (int w = 0; w < length; w++) {
            if (w > 0) {
                strcat(queries[q], " ");
            }
            strcat(queries[q], words[random_int(n_words)]);
        }
    }
}

static double time_queries(const Index *idx) { // seconds to run one query on average
    int out[MAX_K];
    long total = 0;
    int rounds = ROUNDS * 3;
    clock_t start = clock();
    for (int r = 0; r < rounds; r++) {
        for (int q = 0; q < N_QUERIES; q++) {
            total = total + placeholder_search(idx, queries[q], TOP_K, out);
        }
    }
    double seconds = (double)(clock() - start) / CLOCKS_PER_SEC;
    sink = sink + total;
    return seconds / rounds / N_QUERIES;
}

static void split_words(const Index *idx, int n_docs) { // splits the words by how many documents contain them, rare is under 1%, medium is 1-20%, common is over 20%
    for (int b = 0; b < 3; b++) {
        pool_count[b] = 0;
        pool_docs_sum[b] = 0;
    }
    all_count = 0;
    for (int b = 0; b < NUM_BUCKETS; b++) {
        for (Term *t = (*idx).buckets[b]; t != NULL; t = (*t).next) {
            double fraction = (double)(*t).doc_count / n_docs;
            int band;
            if (fraction < 0.01) { // rare
                band = 0;
            } else if (fraction <= 0.20) { // medium
                band = 1;
            } else { // common
                band = 2;
            }
            pool[band][pool_count[band]] = (*t).text;
            pool_count[band]++;
            pool_docs_sum[band] = pool_docs_sum[band] + (*t).doc_count;
            all_words[all_count] = (*t).text;
            all_count++;
        }
    }
}

static void run_experiment_e(const Index *idx, int n_docs) { //uses the groups made by split_words
    sel_docs = n_docs;
    const char *names[3] = {"rare (<1 percent of docs)", "medium (1-20 percent)", "common (>20 percent)"};
    for (int b = 0; b < 3; b++) {
        band_us[b] = 0;
        band_qps[b] = 0;
        band_avg_docs[b] = 0;
        if (pool_count[b] == 0) { // nothing to test in this group
            continue;
        }
        band_avg_docs[b] = pool_docs_sum[b] / pool_count[b];
        make_queries(pool[b], pool_count[b], 1);
        double seconds = time_queries(idx);
        band_us[b] = seconds * 1e6;
        band_qps[b] = 1 / seconds;
        record("E_selectivity", n_docs, names[b], band_us[b], "us_per_query");
    }
    const char **words = pool[1];
    int n_words = pool_count[1];
    if (n_words < 10) {
        words = all_words;
        n_words = all_count;
    }
    for (int i = 0; i < 5; i++) {
        make_queries(words, n_words, lengths[i]);
        double seconds = time_queries(idx);
        length_us[i] = seconds * 1e6;
        length_qps[i] = 1 / seconds;
        char item[32];
        snprintf(item, sizeof item, "%d words", lengths[i]);
        record("E_query_length", n_docs, item, length_us[i], "us_per_query");
    }
}

int main(int argc, char **argv) {
    int max_docs = MAX_DOCS;
    if (argc > 1) {
        max_docs = atoi(argv[1]);
    }
    int n_sizes = 0;
    for (int i = 0; i < N_SIZES; i++) {
        if (sizes[i] <= max_docs) {
            n_sizes++;
        }
    }
    if (n_sizes == 0) {
        printf("Usage: %s [largest collection size, at least 100]\n", argv[0]);
        return 1;
    }

    int sel_index = 0; //runs on the biggest size that is at most 5000
    for (int i = 0; i < n_sizes; i++) {
        if (sizes[i] <= 5000) {
            sel_index = i;
        }
    }

    csv = fopen("bench_index_results.csv", "w");
    if (csv != NULL) {
        fprintf(csv, "experiment,docs,item,value,unit\n");
    }

    printf("Making the fake corpus (%d-%d words per document)...\n", MIN_DOC_LEN, MAX_DOC_LEN);
    make_vocab();
    make_corpus(sizes[n_sizes - 1]);

    for (int s = 0; s < n_sizes; s++) {
        int n_docs = sizes[s];
        printf("  measuring %d documents...\n", n_docs);

        // build both indexes from the same words
        Index hash;
        SortedIndex sorted;
        build_hash_ms[s] = build_hash_time(&hash, n_docs);
        build_sorted_ms[s] = build_sorted_time(&sorted, n_docs);
        n_tokens[s] = doc_start[n_docs];
        n_terms[s] = hash.unique_terms;
        n_postings[s] = hash.posting_count;
        mem_hash[s] = hash_index_memory_bytes(&hash) / 1048576.0; // in MB
        mem_sorted[s] = sorted_memory_bytes(&sorted) / 1048576.0;

        // lookups
        const char **found = malloc(N_LOOKUPS * sizeof(char *));
        const char **missing = malloc(N_LOOKUPS * sizeof(char *));
        if (found == NULL || missing == NULL) {
            printf("out of memory\n");
            exit(1);
        }
        for (int i = 0; i < N_LOOKUPS; i++) {
            found[i] = sorted.terms[random_int(sorted.num_terms)].text; // a random word that exists
            for (int j = 0; j < 5; j++) {
                missing_text[i][j] = 'a' + random_int(26);
            }
            missing_text[i][5] = '9'; // words never have digits so this word never exists
            missing_text[i][6] = '\0';
            missing[i] = missing_text[i];
        }
        long found_hash;
        long found_sorted;
        long missing_hash;
        long missing_sorted;
        hit_hash_ns[s] = time_hash_lookups(&hash, found, N_LOOKUPS, &found_hash);
        hit_sorted_ns[s] = time_sorted_lookups(&sorted, found, N_LOOKUPS, &found_sorted);
        miss_hash_ns[s] = time_hash_lookups(&hash, missing, N_LOOKUPS, &missing_hash);
        miss_sorted_ns[s] = time_sorted_lookups(&sorted, missing, N_LOOKUPS, &missing_sorted);
        same_answers[s] = 0;
        if (found_hash == found_sorted && missing_hash == missing_sorted && missing_hash == 0) { // both indexes must give the same answers
            same_answers[s] = 1;
        }
        sink = sink + found_hash;
        free(found);
        free(missing);

        //3 word queries from medium words
        split_words(&hash, n_docs);
        if (pool_count[1] >= 10) {
            make_queries(pool[1], pool_count[1], 3);
        } else {
            make_queries(all_words, all_count, 3);
        }
        double seconds = time_queries(&hash);
        search_us[s] = seconds * 1e6;
        search_qps[s] = 1 / seconds;

        if (s == sel_index) {
            run_experiment_e(&hash, n_docs);
        }

        record("C_build_ms", n_docs, "hash", build_hash_ms[s], "ms");
        record("C_build_ms", n_docs, "sorted", build_sorted_ms[s], "ms");
        record("C_lookup_hit_ns", n_docs, "hash", hit_hash_ns[s], "ns");
        record("C_lookup_hit_ns", n_docs, "sorted", hit_sorted_ns[s], "ns");
        record("C_lookup_miss_ns", n_docs, "hash", miss_hash_ns[s], "ns");
        record("C_lookup_miss_ns", n_docs, "sorted", miss_sorted_ns[s], "ns");
        record("C_memory_mb", n_docs, "hash", mem_hash[s], "MB");
        record("C_memory_mb", n_docs, "sorted", mem_sorted[s], "MB");
        record("D_search_us", n_docs, "3-word query", search_us[s], "us_per_query");
        record("D_throughput", n_docs, "3-word query", search_qps[s], "queries_per_sec");

        index_free(&hash);
        sorted_free(&sorted);
    }

    // print the tables
    printf("\n=== Experiment C: hash index vs sorted index ===\n\n");
    printf("Build time (ms)\n");
    printf("%8s %10s %8s %10s | %10s %10s %12s\n", "docs", "tokens", "terms", "postings", "hash", "sorted", "sorted/hash");
    for (int s = 0; s < n_sizes; s++) {
        printf("%8d %10ld %8d %10d | %10.2f %10.2f %12.2f\n", sizes[s], n_tokens[s], n_terms[s], n_postings[s], build_hash_ms[s], build_sorted_ms[s], build_sorted_ms[s] / build_hash_ms[s]);
    }
    printf("\nLookup time (nanoseconds per lookup, %d lookups)\n", N_LOOKUPS);
    printf("%8s | %12s %12s | %12s %12s | %s\n", "docs", "hash:found", "sorted:found", "hash:absent", "sorted:absent", "same answers?");
    for (int s = 0; s < n_sizes; s++) {
        const char *same = "yes";
        if (same_answers[s] == 0) {
            same = "NO  <-- bug";
        }
        printf("%8d | %12.1f %12.1f | %12.1f %12.1f | %s\n", sizes[s], hit_hash_ns[s], hit_sorted_ns[s], miss_hash_ns[s], miss_sorted_ns[s], same);
    }
    printf("\nMemory used by the index (MB)\n");
    printf("%8s | %10s %10s %12s\n", "docs", "hash", "sorted", "sorted/hash");
    for (int s = 0; s < n_sizes; s++) {
        printf("%8d | %10.2f %10.2f %12.2f\n", sizes[s], mem_hash[s], mem_sorted[s], mem_sorted[s] / mem_hash[s]);
    }

    printf("\n=== Experiment D: corpus scaling (3 word queries, top %d) ===\n\n", TOP_K);
    printf("%8s | %18s %18s\n", "docs", "latency (us/query)", "throughput (q/s)");
    for (int s = 0; s < n_sizes; s++) {
        printf("%8d | %18.1f %18.0f\n", sizes[s], search_us[s], search_qps[s]);
    }

    const char *names[3] = {"rare (<1 percent of docs)", "medium (1-20 percent)", "common (>20 percent)"};
    printf("\n=== Experiment E: query selectivity and length (%d documents) ===\n\n", sel_docs);
    printf("One word queries by how common the word is\n");
    printf("%-22s %8s %14s | %14s %14s\n", "word group", "words", "avg docs hit", "us/query", "queries/sec");
    for (int b = 0; b < 3; b++) {
        printf("%-22s %8d %14.1f | %14.1f %14.0f\n", names[b], pool_count[b], band_avg_docs[b], band_us[b], band_qps[b]);
    }
    printf("\nQuery length (words picked from the medium group)\n");
    printf("%8s | %14s %14s\n", "words", "us/query", "queries/sec");
    for (int i = 0; i < 5; i++) {
        printf("%8d | %14.1f %14.0f\n", lengths[i], length_us[i], length_qps[i]);
    }

    printf("\n(checksum %ld - ignore, it only stops the compiler skipping the work)\n", sink);
    if (csv != NULL) {
        fclose(csv);
        printf("Saved bench_index_results.csv\n");
    }
    return 0;
}
