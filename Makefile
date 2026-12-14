gpkg: main.c
	cc -Og -g3 -Wall -Wextra \
	    -fsanitize=address,undefined \
	    -fno-omit-frame-pointer \
			-o gpkg main.c
