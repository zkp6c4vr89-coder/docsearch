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

int evaluate_corpus(const Index *idx, const char *queries_file, const QrelList *qrels, int k, const char *out_file) { // Runs all queries, scores the results, and saves the average precision, recall and mrr
    if (k < 1 || k > MAX_K) { 
        fprintf(stderr, "Error: K must be 1..%d\n", MAX_K); 
        return -1; 
    }

    FILE *qf = fopen(queries_file, "r");
    if (qf == NULL) { 
        fprintf(stderr, "Error: cannot open '%s'\n", queries_file); 
        return -1; 
    }

    double sum_precision = 0;
    double sum_recall = 0;
    double sum_rr = 0;
    double sum_ap = 0;
    double sum_ndcg = 0;
    int evaluated = 0; // queries already judged
    int query_number = 0; // position in the file (starts at 1)
    char line[4096];

    while (fgets(line, sizeof line, qf) != NULL) {
        line[strcspn(line, "\r\n")] = '\0';
        if (line[0] == '\0') {
            continue; // skip blank lines
        }
        query_number++;

        int relevant[MAX_RELEVANT]; // which documents were judged relevant for this query
        int n_relevant = qrels_relevant_docs(qrels, query_number, relevant, MAX_RELEVANT);
        if (n_relevant == 0) {
            continue; // no judgements means cant be scored
        }

        int doc_ids[MAX_K];
        int n_results = placeholder_search(idx, line, k, doc_ids);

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
    fclose(qf);
    if (evaluated == 0) {
        fprintf(stderr, "No queries had judgements. Check query numbering and qrels format.\n");
        return -1;
    }
    double avg_p = sum_precision / evaluated; // avg precision
    double avg_r = sum_recall / evaluated; // avg recall
    double mrr = sum_rr / evaluated; // mean reciprocal rank
    double map = sum_ap / evaluated; // mean average precision
    double ndcg = sum_ndcg / evaluated; // avg ndcg

    FILE *out = fopen(out_file, "w"); // same text is printed and saved to output file
    if (out == NULL) {
        fprintf(stderr, "Error: cannot open '%s' for writing\n", out_file);
        return -1;
    }
    for (int pass = 0; pass < 2; pass++){
        FILE *dest = out;
        if (pass == 0){
            dest = stdout;
        }
        fprintf(dest, "Evaluated %d queries with judgements.\n", evaluated);
        fprintf(dest, "Relevant means: judgement >= %d\n", MIN_RELEVANCE);
        fprintf(dest, "Average Precision: %.4f\n", avg_p);
        fprintf(dest, "Average Recall: %.4f\n", avg_r);
        fprintf(dest, "Mean Reciprocal Rank: %.4f\n", mrr);
        fprintf(dest, "Mean Average Precision: %.4f\n", map);
        fprintf(dest, "Average NDCG: %.4f\n", ndcg);
    }
    fclose(out);
    return 0;
}
