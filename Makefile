CC       = gcc
CFLAGS   = -Wall -Wextra -Werror -std=gnu11 -I$(SRC_DIR)
NAME     = db
SRC_DIR  = src
SRCS     = $(shell find $(SRC_DIR) -name '*.c')
OBJS     = $(SRCS:.c=.o)
HEADERS  = $(shell find $(SRC_DIR) -name '*.h')

all: $(NAME)

$(NAME): $(OBJS)
	$(CC) $(CFLAGS) -o $(NAME) $(OBJS)

$(OBJS): $(HEADERS)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

# Sanitizer build: separate objects (build/asan/) and binary (db-asan), so the
# default build and its flags are untouched.
ASAN_NAME     = db-asan
ASAN_DIR      = build/asan
# -fno-sanitize-recover=undefined: the first UBSan error aborts the process
# instead of printing and continuing, so a UB regression fails the test run.
ASAN_CFLAGS   = $(CFLAGS) -g -fsanitize=address,undefined \
                -fno-sanitize-recover=undefined -fno-omit-frame-pointer
ASAN_OBJS     = $(patsubst $(SRC_DIR)/%.c,$(ASAN_DIR)/%.o,$(SRCS))

asan: $(ASAN_NAME)

$(ASAN_NAME): $(ASAN_OBJS)
	$(CC) $(ASAN_CFLAGS) -o $(ASAN_NAME) $(ASAN_OBJS)

$(ASAN_DIR)/%.o: $(SRC_DIR)/%.c $(HEADERS)
	@mkdir -p $(dir $@)
	$(CC) $(ASAN_CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS)
	rm -rf build

fclean: clean
	rm -f $(NAME) $(ASAN_NAME)

re: fclean all

test: $(NAME)
	bundle exec rspec test/

# Fails on a direct cast to uint32_t * or on a function returning uint32_t *:
# node fields must go through read_u32/write_u32 (see src/btree/node.h).
check-alignment:
	@if grep -rnE '\(\s*(const\s+)?uint32_t\s*\*\s*\)|^\s*(static\s+)?(inline\s+)?uint32_t\s*\*\s*\w+\s*\(' $(SRC_DIR); then \
		echo "error: uint32_t pointer cast or pointer-returning function found; use read_u32/write_u32"; \
		exit 1; \
	fi
	@echo "check-alignment: ok"

.PHONY: all asan check-alignment clean fclean re test
