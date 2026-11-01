#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include "loader.h"
#include <limits.h>



Elf32_Ehdr *ehdr = NULL;
Elf32_Phdr *phdr = NULL;
int fd = -1;



/* Store the starting virtual address of every page allocated on demand. */
typedef struct {
    uintptr_t address;
} PageInfo;



PageInfo *page_table = NULL;
int allocated_page_count = 0;
int page_table_capacity = 0;
int total_page_faults = 0;
int total_page_allocations = 0;
unsigned long long internal_fragmentation_bytes = 0;



/* The signal disposition that was active before installing our handler. */
struct sigaction old_action;
int handler_installed = 0;



/* Read exactly 'size' bytes beginning at a file offset. */
int read_file(int file, void *buffer, size_t size, off_t offset)
{
    size_t bytes_read = 0;
    while (bytes_read < size) {
        ssize_t result = pread(file, (char *)buffer + bytes_read, size - bytes_read, offset + (off_t)bytes_read);
        if (result < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (result == 0)
            return -1;
        bytes_read += (size_t)result;
    }

    return 0;
}



/* Check whether an address belongs to the memory range of a PT_LOAD segment. */
int find_segment(uintptr_t address)
{
    for (int i = 0; i < ehdr->e_phnum; i++) {
        if (phdr[i].p_type != PT_LOAD || phdr[i].p_memsz == 0)
            continue;
        uint64_t start = (uint64_t)phdr[i].p_vaddr;
        uint64_t end = start + (uint64_t)phdr[i].p_memsz;
        if ((uint64_t)address >= start && (uint64_t)address < end)
            return i;
    }
    return -1;
}



/* Check whether the page containing an address has already been allocated. */
int check_page_allocation(uintptr_t page_address)
{
    for (int i = 0; i < allocated_page_count; i++) {
        if (page_table[i].address == page_address)
            return 1;
    }
    return 0;
}



/* For a fault that the loader cannot handle, restore the previous SIGSEGV disposition. Returning from this handler retries the faulting instruction; the previous disposition then handles it (normally the default action). */
void fault_handling(const char *message, size_t message_length)
{
    if (message != NULL && message_length > 0)
        (void)write(STDERR_FILENO, message, message_length);

    if (sigaction(SIGSEGV, &old_action, NULL) == -1)
        _exit(128 + SIGSEGV);
}



/* Map one page and load every PT_LOAD portion which overlaps it. The page is initially read/write so the file contents can be copied. Anonymous mmap memory is zero-filled, which also supplies the BSS bytes. */
int load_page(uintptr_t page_address, int *final_protection, int *useful_byte_count)
{
    uint64_t page_start = (uint64_t)page_address;
    uint64_t page_end = page_start + PAGE_SIZE;
    unsigned char useful_bytes[PAGE_SIZE] = {0};
    int protection = 0;
    for (int i = 0; i < ehdr->e_phnum; i++) {
        uint64_t segment_start;
        uint64_t segment_end;
        uint64_t file_end;
        uint64_t copy_start;
        uint64_t copy_end;
        off_t file_offset;
        size_t bytes_to_copy;
        if (phdr[i].p_type != PT_LOAD || phdr[i].p_memsz == 0)
            continue;
        segment_start = (uint64_t)phdr[i].p_vaddr;
        segment_end = segment_start + (uint64_t)phdr[i].p_memsz;
        copy_start = page_start > segment_start ? page_start : segment_start;
        copy_end = page_end < segment_end ? page_end : segment_end;
        if (copy_start >= copy_end)
            continue;
        for (uint64_t address = copy_start; address < copy_end; address++)
            useful_bytes[address - page_start] = 1;
        if (phdr[i].p_flags & PF_R)
            protection |= PROT_READ;
        if (phdr[i].p_flags & PF_W)
            protection |= PROT_WRITE;
        if (phdr[i].p_flags & PF_X)
            protection |= PROT_EXEC;
        file_end = segment_start + (uint64_t)phdr[i].p_filesz;
        if (copy_start < file_end) {
            uint64_t actual_copy_end = copy_end < file_end ? copy_end : file_end;
            if (copy_start < actual_copy_end) {
                uint64_t offset = (uint64_t)phdr[i].p_offset + (copy_start - segment_start);
                uint64_t length = actual_copy_end - copy_start;
                if (offset > (uint64_t)INT64_MAX || length > SIZE_MAX)
                    return -1;
                file_offset = (off_t)offset;
                bytes_to_copy = (size_t)length;
                if (read_file(fd, (void *)(uintptr_t)copy_start, bytes_to_copy, file_offset) == -1)
                    return -1;
            }
        }
    }
    *useful_byte_count = 0;
    for (int i = 0; i < PAGE_SIZE; i++) {
        if (useful_bytes[i])
            (*useful_byte_count)++;
    }
    *final_protection = protection;
    return 0;
}



/* Handle a SIGSEGV caused by accessing an unmapped page inside a PT_LOAD segment. Once the page is mapped and populated, returning from this function lets the CPU retry the interrupted instruction. */
void segfault_handler(int signum, siginfo_t *info, void *context)
{
    uintptr_t fault_address;
    uintptr_t page_address;
    void *mapped_page;
    int final_protection = 0;
    int useful_bytes = 0;
    (void)context;
    if (info == NULL || info->si_code != SEGV_MAPERR) {
        const char message[] =
            "SimpleSmartLoader: SIGSEGV is not an unmapped-page fault\n";
        fault_handling(message, sizeof(message) - 1);
        return;
    }
    fault_address = (uintptr_t)info->si_addr;
    if (find_segment(fault_address) == -1) {
        const char message[] = "SimpleSmartLoader: fault address is outside every PT_LOAD segment\n";
        fault_handling(message, sizeof(message) - 1);
        return;
    }
    page_address = fault_address & ~((uintptr_t)PAGE_SIZE - 1U);
    if (check_page_allocation(page_address)) {
        const char message[] = "SimpleSmartLoader: fault occurred on an already allocated page\n";
        fault_handling(message, sizeof(message) - 1);
        return;
    }
    if (allocated_page_count >= page_table_capacity) {
        const char message[] = "SimpleSmartLoader: page tracking capacity exceeded\n";
        fault_handling(message, sizeof(message) - 1);
        return;
    }
    mapped_page = mmap((void *)page_address, PAGE_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (mapped_page == MAP_FAILED) {
        const char message[] = "SimpleSmartLoader: mmap failed while handling a page fault\n";
        fault_handling(message, sizeof(message) - 1);
        return;
    }
    if (mapped_page != (void *)page_address) {
        const char message[] = "SimpleSmartLoader: mmap did not return the requested address\n";
        (void)munmap(mapped_page, PAGE_SIZE);
        fault_handling(message, sizeof(message) - 1);
        return;
    }
    if (load_page(page_address, &final_protection, &useful_bytes) == -1) {
        const char message[] = "SimpleSmartLoader: unable to read the required segment bytes\n";
        (void)munmap(mapped_page, PAGE_SIZE);
        fault_handling(message, sizeof(message) - 1);
        return;
    }
    if (mprotect(mapped_page, PAGE_SIZE, final_protection) == -1) {
        const char message[] = "SimpleSmartLoader: mprotect failed while loading a page\n";
        (void)munmap(mapped_page, PAGE_SIZE);
        fault_handling(message, sizeof(message) - 1);
        return;
    }
    page_table[allocated_page_count].address = page_address;
    allocated_page_count++;
    total_page_faults++;
    total_page_allocations++;
    internal_fragmentation_bytes += PAGE_SIZE - useful_bytes;
    (void)signum;
}



/* Check the basic ELF header fields before reading the program headers. */
int check_elf()
{
    if (memcmp(ehdr->e_ident, ELFMAG, SELFMAG) != 0) {
        fprintf(stderr, "Not an ELF file\n");
        return -1;
    }
    if (ehdr->e_ident[EI_CLASS] != ELFCLASS32 ||
        ehdr->e_ident[EI_DATA] != ELFDATA2LSB ||
        ehdr->e_machine != EM_386 ||
        ehdr->e_type != ET_EXEC) {

        fprintf(stderr, "Unsupported ELF executable\n");
        return -1;
    }

    return 0;
}



/* Allocate only the page-tracking metadata, not any executable segment pages. */
int track_page()
{
    uint64_t maximum_pages = 0;
    for (int i = 0; i < ehdr->e_phnum; i++) {
        uint64_t segment_start;
        uint64_t segment_end;
        uint64_t first_page;
        uint64_t last_page;
        if (phdr[i].p_type != PT_LOAD || phdr[i].p_memsz == 0)
            continue;
        segment_start = (uint64_t)phdr[i].p_vaddr;
        segment_end = segment_start + (uint64_t)phdr[i].p_memsz;
        first_page = segment_start & ~((uint64_t)PAGE_SIZE - 1U);
        last_page = (segment_end - 1U) & ~((uint64_t)PAGE_SIZE - 1U);
        maximum_pages += ((last_page - first_page) / PAGE_SIZE) + 1U;
    }
    if (maximum_pages == 0 || maximum_pages > INT_MAX) {
        fprintf(stderr, "SimpleSmartLoader: invalid page tracking capacity\n");
        return -1;
    }
    page_table_capacity = (int)maximum_pages;
    page_table = calloc((size_t)page_table_capacity, sizeof(PageInfo));
    if (page_table == NULL) {
        page_table_capacity = 0;
        fprintf(stderr, "SimpleSmartLoader: unable to allocate page tracking table\n");
        return -1;
    }
    allocated_page_count = 0;
    return 0;
}



/* Release all pages and metadata allocated by the loader. */
void loader_cleanup()
{
    if (handler_installed) {
        (void)sigaction(SIGSEGV, &old_action, NULL);
        handler_installed = 0;
    }
    for (int i = 0; i < allocated_page_count; i++)
        (void)munmap((void *)page_table[i].address, PAGE_SIZE);
    free(page_table);
    page_table = NULL;
    allocated_page_count = 0;
    page_table_capacity = 0;
    free(ehdr);
    ehdr = NULL;
    free(phdr);
    phdr = NULL;
    if (fd >= 0) {
        (void)close(fd);
        fd = -1;
    }
}



/* Open the ELF file, install the handler, and execute its entry point. */
void load_and_run_elf(char *exe)
{
    struct stat file_info;
    struct sigaction action;
    size_t program_header_size;
    int result;
    int entry_point_found = 0;
    total_page_faults = 0;
    total_page_allocations = 0;
    internal_fragmentation_bytes = 0;
    fd = open(exe, O_RDONLY);
    if (fd < 0) {
        perror("SimpleSmartLoader: open failed");
        return;
    }
    if (fstat(fd, &file_info) == -1) {
        perror("SimpleSmartLoader: fstat failed");
        return;
    }
    ehdr = malloc(sizeof(Elf32_Ehdr));
    if (ehdr == NULL) {
        fprintf(stderr, "SimpleSmartLoader: unable to allocate ELF header\n");
        return;
    }
    if (read_file(fd, ehdr, sizeof(Elf32_Ehdr), 0) == -1) {
        fprintf(stderr, "SimpleSmartLoader: unable to read ELF header\n");
        return;
    }
    if (check_elf() == -1)
        return;
    if (ehdr->e_ehsize != sizeof(Elf32_Ehdr) ||
        ehdr->e_phentsize != sizeof(Elf32_Phdr) ||
        ehdr->e_phnum == 0) {
        fprintf(stderr, "Invalid ELF program header information\n");
        return;
    }
    program_header_size = (size_t)ehdr->e_phnum * sizeof(Elf32_Phdr);
    if ((uint64_t)ehdr->e_phoff + program_header_size > (uint64_t)file_info.st_size) {
        fprintf(stderr, "SimpleSmartLoader: program-header table is outside the file\n");
        return;
    }
    phdr = malloc(program_header_size);
    if (phdr == NULL) {
        fprintf(stderr, "SimpleSmartLoader: unable to allocate program headers\n");
        return;
    }
    if (read_file(fd, phdr, program_header_size, (off_t)ehdr->e_phoff) == -1) {
        fprintf(stderr, "SimpleSmartLoader: unable to read program headers\n");
        return;
    }
    for (int i = 0; i < ehdr->e_phnum; i++) {
        uint64_t segment_end;
        uint64_t file_end;
        if (phdr[i].p_type != PT_LOAD)
            continue;
        if (phdr[i].p_filesz > phdr[i].p_memsz) {
            fprintf(stderr, "SimpleSmartLoader: p_filesz is larger than p_memsz\n");
            return;
        }
        segment_end = (uint64_t)phdr[i].p_vaddr + phdr[i].p_memsz;
        file_end = (uint64_t)phdr[i].p_offset + phdr[i].p_filesz;
        if (segment_end > 0x100000000ULL || file_end > (uint64_t)file_info.st_size) {
            fprintf(stderr, "SimpleSmartLoader: invalid PT_LOAD range\n");
            return;
        }
        if ((phdr[i].p_flags & PF_X) != 0 &&
            (uint64_t)ehdr->e_entry >= phdr[i].p_vaddr && (uint64_t)ehdr->e_entry < (uint64_t)phdr[i].p_vaddr + phdr[i].p_filesz) {
            entry_point_found = 1;
        }
    }
    if (!entry_point_found) {
        fprintf(stderr, "SimpleSmartLoader: entry point is not in an executable PT_LOAD segment\n");
        return;
    }
    if (track_page() == -1)
        return;
    memset(&action, 0, sizeof(action));
    action.sa_sigaction = segfault_handler;
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_SIGINFO;
    if (sigaction(SIGSEGV, &action, &old_action) == -1) {
        perror("SimpleSmartLoader: sigaction failed");
        return;
    }
    handler_installed = 1;
    {
        int (*_start)(void) = (int (*)(void))(uintptr_t)ehdr->e_entry;
        result = _start();
    }
    if (sigaction(SIGSEGV, &old_action, NULL) == -1) {
        perror("SimpleSmartLoader: unable to restore previous SIGSEGV action");
    } else {
        handler_installed = 0;
    }
    printf("User _start return value = %d\n", result);
    printf("\n----- SimpleSmartLoader Statistics -----\n");
    printf("Total Page Faults: %d\n", total_page_faults);
    printf("Total Page Allocations: %d\n", total_page_allocations);
    printf("Total Internal Fragmentation: %.2f KB\n",
           (double)internal_fragmentation_bytes / 1024.0);
}


