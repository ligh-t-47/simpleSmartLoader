#ifndef LOADER_H
#define LOADER_H

#include <stdio.h>
#include <elf.h>
#include <string.h>
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>
#include <assert.h>
#include <stdint.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <errno.h>
#include <limits.h>

#define PAGE_SIZE 4096

void load_and_run_elf(char *exe);
void loader_cleanup(void);

#endif
