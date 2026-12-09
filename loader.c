#define _POSIX_C_SOURCE 200809L
#include <string.h>
#include <ctype.h>
#include <dirent.h>
#include <sys/stat.h>
#include "common.h"

char *read_whole_file(const char *path, long *out_size) {

//open the file
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        fprintf(stderr, "Warning: could not open '%s'\n", path);
    return NULL;
    }
// find its size by jumping to the end
   if (fseek(fp, 0, SEEK_END) != 0) {
        fprintf(stderr, "Warning: could not seek in '%s'\n", path);
        fclose(fp);
        return NULL;
    }
    long size = ftell(fp);
    if (size < 0) {
        fprintf(stderr, "Warning: could not get size of '%s'\n", path);
        fclose(fp);
        return NULL;
    }
// go back to the start
    rewind(fp);

// allocate size
    char *buffer = malloc((size_t)size +1);
    if (buffer == NULL){
        fprintf(stderr, "Error: out of memory reading '%s'\n", path);
        fclose(fp);
        return NULL;
    }

// read and terminate 
    size_t bytes_read = fread(buffer, 1, (size_t)size, fp);
    if (bytes_read != (size_t)size) {
        fprintf(stderr, "Warning: could not read all of '%s'\n", path);
        free(buffer);
        fclose(fp);
        return NULL;
    }
    buffer[bytes_read] = '\0';

// close the file and handover 
    fclose(fp);

    if (out_size != NULL) {
        *out_size = (long)bytes_read;
    }
    return buffer;   /* caller must free() this */
}


// fills one Document record, the same way for both loaders
static void init_doc(Document *d, int id, const char *path)
{
    d->id = id;
    strcpy(d->path, path);
    d->total_terms = 0;
    d->unique_terms = 0;
    d->title = NULL;
    d->text = NULL;
    d->text_len = 0;
}

Document *load_collection(const char *list_path, int *out_count)
{
    *out_count = 0;

// Open the list of paths
    FILE *list = fopen(list_path, "r");
    if (list == NULL) {
        fprintf(stderr, "Error: could not open '%s'\n", list_path);
        return NULL;
    }

// First pass, Counts most number of documents possible
    char line[MAX_PATH_LEN];
    int max_docs = 0;
    while (fgets(line, sizeof line, list) != NULL) {
        max_docs++;
    }

    if (max_docs == 0) {
        fprintf(stderr, "Error: '%s' is empty\n", list_path);
        fclose(list);
        return NULL;
    }

// allocates space for max number of docs
    Document *docs = malloc((size_t)max_docs * sizeof(Document));
    if (docs == NULL) {
        fprintf(stderr, "Error: out of memory for %d documents\n", max_docs);
        fclose(list);
        return NULL;
    }

// second pass
    rewind(list);

// clean each line
    int count = 0;
    while (fgets(line, sizeof line, list) != NULL) {
// cut off line ending
        line[strcspn(line, "\r\n")] = '\0';

// Skip blanks
        if (line[0] == '\0') {
            continue;
        }

// check id file can be read
        FILE *test = fopen(line, "rb");
        if (test == NULL) {
            fprintf(stderr, "Warning: skipping '%s' (cannot open)\n", line);
            continue;
        }
        fclose(test);

// store in the next free slot & ID == Position
    init_doc(&docs[count], count, line);
    count ++;
    }

// close the list and report
    fclose(list);
    printf("Loaded %d documents from '%s'\n", count, list_path);

    *out_count = count;
    return docs;   
}

// a growable list of path strings
typedef struct {
    char **items;
    int count;
    int cap;
} PathList;

static int path_list_add(PathList *pl, const char *path)
{
    if (pl->count == pl->cap) {
        int new_cap = (pl->cap == 0) ? 64 : pl->cap * 2;
        char **bigger = realloc(pl->items, (size_t)new_cap * sizeof(char *));
        if (bigger == NULL) {
            return 0;
        }
        pl->items = bigger;
        pl->cap = new_cap;
    }

    char *copy = malloc(strlen(path) + 1);
    if (copy == NULL) {
        return 0;
    }
    strcpy(copy, path);
    pl->items[pl->count] = copy;
    pl->count++;
    return 1;
}

static void path_list_free(PathList *pl)
{
    for (int i = 0; i < pl->count; i++) {
        free(pl->items[i]);
    }
    free(pl->items);
    pl->items = NULL;
    pl->count = 0;
    pl->cap = 0;
}

// 1 if the file name starts with "readme" in any case (README, README.TXT, readme.md...).
// Datasets ship these to describe themselves, they are not documents.
static int is_readme(const char *name)
{
    const char *r = "readme";
    for (int i = 0; r[i] != '\0'; i++) {
        if (tolower((unsigned char)name[i]) != r[i]) {
            return 0;
        }
    }
    return 1;
}

// adds every file under dir, including subfolders, to pl
static void collect_files(const char *dir, PathList *pl)
{
    DIR *d = opendir(dir);
    if (d == NULL) {
        fprintf(stderr, "Warning: cannot open folder '%s'\n", dir);
        return;
    }

    struct dirent *entry;
    while ((entry = readdir(d)) != NULL) {
        // skip ".", ".." and hidden files like .DS_Store
        if (entry->d_name[0] == '.') {
            continue;
        }
        // skip the dataset's own README, it is not a document
        if (is_readme(entry->d_name)) {
            continue;
        }

        char path[MAX_PATH_LEN];
        int len = snprintf(path, sizeof path, "%s/%s", dir, entry->d_name);
        if (len < 0 || len >= (int)sizeof path) {
            fprintf(stderr, "Warning: path too long, skipping '%s/%s'\n", dir, entry->d_name);
            continue;
        }

        struct stat st;
        if (stat(path, &st) != 0) {
            continue;
        }

        if (S_ISDIR(st.st_mode)) {
            collect_files(path, pl);              // go into the subfolder
        } else if (S_ISREG(st.st_mode)) {
            if (!path_list_add(pl, path)) {
                fprintf(stderr, "Error: out of memory listing '%s'\n", dir);
                break;
            }
        }
    }
    closedir(d);
}

// qsort hands us pointers to the array slots, and each slot holds a char *
static int compare_paths(const void *a, const void *b)
{
    const char *const *pa = a;
    const char *const *pb = b;
    return strcmp(*pa, *pb);
}

Document *load_folder(const char *dir, int *out_count)
{
    *out_count = 0;

    PathList pl = { NULL, 0, 0 };
    collect_files(dir, &pl);

    if (pl.count == 0) {
        fprintf(stderr, "Error: no files found in folder '%s'\n", dir);
        path_list_free(&pl);
        return NULL;
    }

    // sort so the IDs are the same on every machine
    qsort(pl.items, (size_t)pl.count, sizeof(char *), compare_paths);

    Document *docs = malloc((size_t)pl.count * sizeof(Document));
    if (docs == NULL) {
        fprintf(stderr, "Error: out of memory for %d documents\n", pl.count);
        path_list_free(&pl);
        return NULL;
    }

    for (int i = 0; i < pl.count; i++) {
        init_doc(&docs[i], i, pl.items[i]);
    }

    int count = pl.count;
    path_list_free(&pl);

    printf("Loaded %d documents from folder '%s'\n", count, dir);
    *out_count = count;
    return docs;   // caller must free() this
}

// decides whether path is a folder or a list file, and loads it
Document *load_input(const char *path, int *out_count)
{
    struct stat st;
    if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
        return load_folder(path, out_count);
    }
    return load_collection(path, out_count);
}