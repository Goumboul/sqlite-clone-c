#include <errno.h>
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

static bool write_all(int fd, const void *data, size_t length)
{
    const unsigned char *cursor = data;

    while (length > 0) {
        ssize_t written = write(fd, cursor, length);

        if (written == -1 && errno == EINTR) {
            continue;
        }
        if (written <= 0) {
            if (written == 0) {
                errno = EIO;
            }
            return false;
        }
        cursor += written;
        length -= (size_t)written;
    }
    return true;
}

bool pager_flush(Pager *pager, uint32_t page_num)
{
    off_t offset = (off_t)page_num * PAGE_SIZE;

    if (pager->pages[page_num] == NULL) {
        printf("Tried to flush null page\n");
        exit(EXIT_FAILURE);
    }
    if (lseek(pager->file_descriptor, offset, SEEK_SET) == -1) {
        perror("Error seeking");
        return false;
    }
    if (!write_all(pager->file_descriptor, pager->pages[page_num], PAGE_SIZE)) {
        perror("Error writing");
        return false;
    }
    return true;
}

bool pager_close(Pager *pager)
{
    bool closed = true;

    for (uint32_t i = 0; i < TABLE_MAX_PAGES; i++) {
        free(pager->pages[i]);
    }
    if (close(pager->file_descriptor) == -1) {
        perror("Error closing db file");
        closed = false;
    }
    free(pager);
    return closed;
}
