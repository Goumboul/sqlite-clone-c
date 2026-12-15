#ifndef PAGER_H
#define PAGER_H

#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

#define PAGE_SIZE (4096)
#define TABLE_MAX_PAGES (100)

typedef struct {
    int file_descriptor;
    off_t file_length;
    uint32_t num_pages;
    void *pages[TABLE_MAX_PAGES];
} Pager;

Pager *pager_open(const char *filename);
void *pager_get_page(Pager *pager, uint32_t page_num);
bool pager_flush(Pager *pager, uint32_t page_num);
bool pager_close(Pager *pager);

#endif
