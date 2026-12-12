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

clean:
	rm -f $(OBJS)

fclean: clean
	rm -f $(NAME)

re: fclean all

test: $(NAME)
	bundle exec rspec test/

.PHONY: all clean fclean re test
