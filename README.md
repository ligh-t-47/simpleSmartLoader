# SimpleSmartLoader : Design Document
## 1. Overview
In this assignment, we upgraded the Assignment 1 SimpleLoader into a SimpleSmartLoader in C. It supports 32-bit x86 ELF `ET_EXEC` executables without glibc references. Unlike the original loader, it does not load all `PT_LOAD` segments before execution. Instead, it allocates and loads each 4 KB page only when the running program accesses that page.



## 2. Working of the Loader
1. `load_and_run_elf()` opens the executable using `open()`, obtains its size using `fstat()`, and reads the ELF header using `read_file()`.
2. `check_elf()` checks the ELF magic number and the basic header fields, including ELF32 class, little-endian format, x86 architecture, `ET_EXEC` type, header sizes, and the presence of program headers.
3. The loader checks that the program-header table lies within the file, allocates memory for `phdr`, and reads the complete table using `read_file()`. It then performs the essential `PT_LOAD` checks: `p_filesz` must not exceed `p_memsz`, segment file and virtual-address ranges must be valid, and the entry point must lie within an executable segment's file-backed range.
4. `track_page()` calculates an upper bound for the number of pages and allocates a page-tracking table. This table is only used for bookkeeping; no executable segment pages are mapped at this stage.
5. The loader installs a `SIGSEGV` handler using `sigaction()` with the `SA_SIGINFO` flag, so the handler can access the faulting address.
6. It calls the ELF entry point directly using `e_entry` and a function pointer. Since the required page has not been mapped yet, the first access to that page causes `SIGSEGV`.
7. `segfault_handler()` checks that the signal represents an unmapped-page fault (`SEGV_MAPERR`). It obtains the faulting address from `info->si_addr`, verifies that it belongs to a `PT_LOAD` segment using `find_segment()`, and rounds it down to the beginning of its 4 KB page.
8. The handler checks whether the page has already been allocated using `check_page_allocation()`. If it is a new valid page, it maps exactly one page at the executable's original virtual address using `mmap()` and `MAP_FIXED_NOREPLACE`.
9. `load_page()` copies the file-backed bytes from every `PT_LOAD` segment that overlaps the page. Anonymous `mmap()` memory is initially zero-filled, which supplies the BSS bytes. The loader then applies the combined permissions of the overlapping segments using `mprotect()`.
10. After a page is loaded successfully, the handler records it in `page_table` and updates the page-fault, page-allocation, and internal-fragmentation counters. Returning from the handler allows the interrupted instruction to be retried, so execution continues. The same process is repeated whenever another unmapped page is accessed.
11. If a fault is not one that the loader can handle, `fault_handling()` prints an error message and restores the previous `SIGSEGV` action instead of treating the fault as a valid page to load.
12. When `_start()` returns, the loader restores the previous `SIGSEGV` action and prints the return value and statistics. The launcher then calls `loader_cleanup()`, which unmaps the allocated pages, frees the metadata, and closes the executable file.



## 3. Data Structures and Functions
- `Elf32_Ehdr *ehdr`: stores the ELF file header.
- `Elf32_Phdr *phdr`: stores the complete program-header table.
- `PageInfo`: stores the starting virtual address of an allocated page.
- `page_table`: tracks the pages allocated by the page-fault handler.
- `read_file()`: reads the requested number of bytes from a file offset using `pread()`. It handles partial reads and retries when interrupted by `EINTR`.
- `find_segment()`: checks whether a faulting address belongs to the memory range of a `PT_LOAD` segment.
- `check_page_allocation()`: checks whether a page has already been allocated.
- `fault_handling()`: prints an error message and restores the previous `SIGSEGV` action when the handler cannot handle a fault.
- `load_page()`: copies the file-backed bytes from all `PT_LOAD` segments overlapping a page, counts the bytes covered by the segment memory ranges, and combines their memory permissions.
- `segfault_handler()`: handles valid unmapped-page faults, maps one page, loads its contents, applies permissions, records the page, and updates the statistics.
- `check_elf()`: checks the ELF magic number and the basic ELF32, little-endian, x86 `ET_EXEC` header fields. The program-header table and essential `PT_LOAD` ranges are checked separately in `load_and_run_elf()`.
- `track_page()`: calculates the maximum page-tracking capacity and allocates the bookkeeping table without mapping executable segment pages.
- `load_and_run_elf()`: reads and checks the ELF information, prepares page tracking, installs the signal handler, and invokes the executable's entry point.
- `loader_cleanup()`: restores the previous signal action if needed, unmaps every allocated page, frees the page table and ELF metadata, and closes the file descriptor.



## 4. Statistics
The loader reports the following after `_start()` returns:
1. **Total page faults:** the number of valid unmapped-page faults successfully handled by the loader.
2. **Total page allocations:** the number of 4 KB pages successfully allocated by the handler.
3. **Total internal fragmentation:** the unused bytes in allocated pages. For each allocated page, this is calculated as 4096 minus the number of bytes covered by the union of all overlapping `PT_LOAD` memory ranges. The total is displayed in KB.



## 5. How to Build and Run
From the main project directory, run:
```
make clean
make
./bin/launch test/sum
```
The `test/Makefile` builds `sum.c` as a 32-bit executable using `-m32 -no-pie -nostdlib`. The included `trace.txt` is a trace from an earlier run of the `sum` test case. It shows three unmapped-page faults, three page mappings, the `_start()` return value, the reported statistics, and cleanup of the mapped pages. The updated source should be rebuilt and rerun in the target Linux/WSL environment before final submission.



## 6. Group Contributions
1. **Deepak Kumar (2025168):** Worked on the project structure, ELF header and Program Header Table setup, loader/launcher integration, Makefiles, and README documentation.
2. **Ansh Dalal (2025080):** Worked on page-fault handling, page-by-page allocation and segment loading, statistics, loader cleanup, and error handling.



## 7. Private GitHub Repository
- Github Repo - https://github.com/ligh-t-47/simpleSmartLoader



## 8. AI Usage
1. We used AI to increase our understanding of the assignment requirements and the concepts involved in implementing a SimpleSmartLoader.
2. We used AI to learn the required C syntax and system calls, including `open()`, `pread()`, `mmap()`, `mprotect()`, and `sigaction()`, and to understand ELF headers, program headers, and function pointers.
3. We used AI for guidance in understanding errors, debugging the implementation, and preparing the documentation.
