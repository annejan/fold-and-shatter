# SPDX-License-Identifier: CC0-1.0
SRC = main.c ../src/take.c ../src/city.c ../src/sand.c ../src/glow.c
take: $(SRC) ../src/take.h
	$(CC) -O2 -g $(SAN) -ffast-math -fno-finite-math-only -Wall -Wextra -Wno-misleading-indentation -o $@ $(SRC) -lm -lpthread
