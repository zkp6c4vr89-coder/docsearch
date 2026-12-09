// evaluate code (Zoyal Ahmed Khan)

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "common.h"

#define MAX_RELEVANT 2000 // judged docs for one query

static int cranfield_number_from_path(const char *path) { //turning a filename into its cranfield number
    const char *base = path;
    for (const char *p = path; *p; p++){ // skipping folder part
        if (*p == '/' || *p == '\\') {
            base = p + 1;
        }
    }
    int number = -1; // -1 means no digits found
    const char *p = base;
    while (*p) {
        if (isdigit((unsigned char)*p)) {
            number = atoi(p); // string to int
            while (isdigit((unsigned char)*p)){
                p++;
            }
        } else {
            p++;
        }
    }
    return number;
}

// adds one query to the growing array, cutting it to QUERY_LEN - 1 characters
static void push_query(QueryText **list, int *n, int *cap, const char *text, size_t len)
{
    if (*n == *cap) {
        *cap = *cap ? *cap * 2 : 64;
        *list = xrealloc(*list, (size_t)*cap * sizeof(QueryText));
    }
    if (len >= QUERY_LEN) {
        len = QUERY_LEN - 1;
    }
    memcpy((*list)[*n].text, text, len);
    (*list)[*n].text[len] = '\0';
    (*n)++;
}

// Reads a query file into *out (caller frees). Two formats:
//  - TREC XML like cran.qry.xml: the text of each <title>...</title>, in file order
//  - anything else: one query per non-blank line
// Queries are numbered by POSITION (1, 2, 3...): Cranfield's <num> values have gaps
// (they go up to 365) while the qrels number the 225 queries 1-225.
// Returns the number of queries, or -1 if the file cannot be read.
int load_queries(const char *path, QueryText **out)
{
    *out = NULL;
    char *text = read_whole_file(path, NULL);
    if (text == NULL) {
        return -1;
    }

    QueryText *list = NULL;
    int n = 0, cap = 0;

    if (strstr(text, "<title>") != NULL) {
        char *p = text;
        while ((p = strstr(p, "<title>")) != NULL) {
            char *start = p + strlen("<title>");
            char *end = strstr(start, "</title>");
            if (end == NULL) {
                break;
            }
            push_query(&list, &n, &cap, start, (size_t)(end - start));
            p = end;
        }
    } else {
        char *line = text;
        while (*line != '\0') {
            size_t len = strcspn(line, "\r\n");
            int blank = 1;
            for (size_t i = 0; i < len; i++) {
                if (!isspace((unsigned char)line[i])) {
                    blank = 0;
                    break;
                }
            }
            if (!blank) {
                push_query(&list, &n, &cap, line, len);
            }
            line += len;
            while (*line == '\r' || *line == '\n') {
                line++;
            }
        }
    }

    free(text);
    *out = list;
    return n;
}

// Runs every query in queries_file with the ranked search, scores the top k against the qrels,
// and puts the averages in *out. Returns 0, or -1 on an error (message printed).
int evaluate_corpus(const Index *idx, const char *queries_file, const QrelList *qrels, int k, EvalResult *out) {
    memset(out, 0, sizeof *out);
    out->k = k;
    if (k < 1 || k > MAX_K) {
        fprintf(stderr, "Error: K must be 1..%d\n", MAX_K);
        return -1;
    }

    QueryText *queries = NULL;
    int nq = load_queries(queries_file, &queries);
    if (nq < 0) {
        fprintf(stderr, "Error: cannot open '%s'\n", queries_file);
        return -1;
    }
    out->queries = nq;

    double sum_precision = 0;
    double sum_recall = 0;
    double sum_rr = 0;
    double sum_ap = 0;
    double sum_ndcg = 0;
    int evaluated = 0; // queries already judged

    for (int q = 0; q < nq; q++) {
        int query_number = q + 1; // position in the file (starts at 1)

        int relevant[MAX_RELEVANT]; // which documents were judged relevant for this query
        int n_relevant = qrels_relevant_docs(qrels, query_number, relevant, MAX_RELEVANT);
        if (n_relevant == 0) {
            continue; // no judgements means cant be scored
        }

        int doc_ids[MAX_K];
        int n_results = placeholder_search(idx, queries[q].text, k, doc_ids);

        int results[MAX_K];
        for (int i = 0; i < n_results; i++){
            results[i] = cranfield_number_from_path((*idx).docs[doc_ids[i]].path);
        }
        sum_precision += precision_at_k(results, n_results, k, relevant, n_relevant);
        sum_recall += recall_at_k(results, n_results, k, relevant, n_relevant);
        sum_rr += reciprocal_rank(results, n_results, relevant, n_relevant);
        sum_ap += average_precision_at_k(results, n_results, k, relevant, n_relevant);
        sum_ndcg += ndcg_at_k(results, n_results, k, relevant, n_relevant);
        evaluated++;
    }
    free(queries);
    if (evaluated == 0) {
        fprintf(stderr, "No queries had judgements. Check query numbering and qrels format.\n");
        return -1;
    }
    out->judged = evaluated;
    out->precision = sum_precision / evaluated; // avg precision
    out->recall = sum_recall / evaluated; // avg recall
    out->mrr = sum_rr / evaluated; // mean reciprocal rank
    out->map = sum_ap / evaluated; // mean average precision
    out->ndcg = sum_ndcg / evaluated; // avg ndcg
    return 0;
}

// prints the averages from evaluate_corpus (the same text goes to the screen and the report)
void print_evaluation(FILE *dest, const EvalResult *r)
{
    fprintf(dest, "Evaluated %d of %d queries (the others have no judgements).\n", r->judged, r->queries);
    fprintf(dest, "Relevant means: judgement >= %d\n", MIN_RELEVANCE);
    fprintf(dest, "Mean P@%d: %.4f\n", r->k, r->precision);
    fprintf(dest, "Mean R@%d: %.4f\n", r->k, r->recall);
    fprintf(dest, "MRR: %.4f\n", r->mrr);
    fprintf(dest, "MAP@%d: %.4f\n", r->k, r->map);
    fprintf(dest, "NDCG@%d: %.4f\n", r->k, r->ndcg);
}
