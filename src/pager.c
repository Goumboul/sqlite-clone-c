#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "pager.h"

static void die(const char *message)
{
    perror(message);
    exit(EXIT_FAILURE);
}

static void *allocate_page(void)
{
    void *page = malloc(PAGE_SIZE);

    if (page == NULL) {
        die("malloc");
    }
    return page;
}

static void seek_to_page(Pager *pager, uint32_t page_num)
{
    off_t offset = (off_t)page_num * PAGE_SIZE;

    if (lseek(pager->file_descriptor, offset, SEEK_SET) == -1) {
        die("Error seeking");
    }
}

static void read_page_from_file(Pager *pager, uint32_t page_num, void *page)
{
    seek_to_page(pager, page_num);
    if (read(pager->file_descriptor, page, PAGE_SIZE) == -1) {
        die("Error reading file");
    }
}

/* Load a page from disk, or create it empty if it lies past the end. */
static void *load_page(Pager *pager, uint32_t page_num)
{
    void *page = allocate_page();

    if (page_num < pager->num_pages) {
        read_page_from_file(pager, page_num, page);
    }
    pager->pages[page_num] = page;
    if (page_num >= pager->num_pages) {
        pager->num_pages = page_num + 1;
    }
    return page;
}

Pager *pager_open(const char *filename)
{
    int fd = open(filename, O_RDWR | O_CREAT, S_IWUSR | S_IRUSR);
    if (fd == -1) {
        printf("Unable to open file\n");
        exit(EXIT_FAILURE);
    }

    off_t file_length = lseek(fd, 0, SEEK_END);
    if (file_length % PAGE_SIZE != 0) {
        printf("Db file is not a whole number of pages. Corrupt file.\n");
        exit(EXIT_FAILURE);
    }

    Pager *pager = malloc(sizeof(Pager));
    if (pager == NULL) {
        die("malloc");
    }
    pager->file_descriptor = fd;
    pager->file_length = file_length;
    pager->num_pages = file_length / PAGE_SIZE;
    for (uint32_t i = 0; i < TABLE_MAX_PAGES; i++) {
        pager->pages[i] = NULL;
    }
    return pager;
}

void *pager_get_page(Pager *pager, uint32_t page_num)
{
    if (page_num >= TABLE_MAX_PAGES) {
        printf("Tried to fetch page number out of bounds. %u >= %d\n",
               page_num, TABLE_MAX_PAGES);
        exit(EXIT_FAILURE);
    }
    if (pager->pages[page_num] == NULL) {
        load_page(pager, page_num);
    }
    return pager->pages[page_num];
}

void pager_flush(Pager *pager, uint32_t page_num)
{
    if (pager->pages[page_num] == NULL) {
        printf("Tried to flush null page\n");
        exit(EXIT_FAILURE);
    }

    seek_to_page(pager, page_num);
    void *page = pager->pages[page_num];
    if (write(pager->file_descriptor, page, PAGE_SIZE) == -1) {
        die("Error writing");
    }
}

void pager_close(Pager *pager)
{
    for (uint32_t i = 0; i < TABLE_MAX_PAGES; i++) {
        free(pager->pages[i]);
    }
    if (close(pager->file_descriptor) == -1) {
        die("Error closing db file");
    }
    free(pager);
}
