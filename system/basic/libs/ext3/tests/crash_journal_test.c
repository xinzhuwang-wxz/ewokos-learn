#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#ifndef EXT3_SOURCE
#define EXT3_SOURCE "../src/ext3fs.c"
#endif
#include EXT3_SOURCE

#define BLOCK_SIZE 4096U
#define BLOCK_COUNT 8192U
#define JOURNAL_BASE 1000U
#define JOURNAL_BLOCKS 1024U
#define TARGET_BLOCK 42U
#define JSB_START 0x1cU

static uint8_t disk[BLOCK_COUNT * BLOCK_SIZE];
static uint32_t writes, flushes, fail_write, fail_flush;
static unsigned checks, cases;

void slog(const char *format, ...) { (void)format; }
str_t* str_new(const char *s) { (void)s; abort(); }
void str_free(str_t *s) { (void)s; abort(); }
int32_t sd_set_block_size(uint32_t n) { (void)n; return 0; }
int32_t sd_set_max_sector_index(uint32_t n) { (void)n; return 0; }
void sd_set_buffer_size(uint32_t n) { (void)n; }
const char* vfs_dir_name(const char* s, char* d, uint32_t n) {
    (void)s; (void)d; (void)n; abort();
}
const char* vfs_file_name(const char* s, char* d, uint32_t n) {
    (void)s; (void)d; (void)n; abort();
}

static void check(int condition) {
    checks++;
    assert(condition);
}

static uint32_t get_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
        ((uint32_t)p[2] << 8) | p[3];
}

static void put_be32(uint8_t *p, uint32_t value) {
    p[0] = (uint8_t)(value >> 24);
    p[1] = (uint8_t)(value >> 16);
    p[2] = (uint8_t)(value >> 8);
    p[3] = (uint8_t)value;
}

static uint8_t *block(uint32_t number) {
    return disk + (size_t)number * BLOCK_SIZE;
}

static uint32_t journal_start(void) {
    return get_be32(block(JOURNAL_BASE) + JSB_START);
}

static int32_t read_disk(int32_t number, void *buf) {
    if(number < 0 || (uint32_t)number >= BLOCK_COUNT)
        return -1;
    memcpy(buf, block((uint32_t)number), BLOCK_SIZE);
    return 0;
}

static int32_t write_disk(int32_t number, const void *buf) {
    if(number < 0 || (uint32_t)number >= BLOCK_COUNT)
        return -1;
    writes++;
    if(fail_write != 0 && writes == fail_write)
        return -1;
    memcpy(block((uint32_t)number), buf, BLOCK_SIZE);
    return 0;
}

static int32_t flush_disk(void) {
    flushes++;
    return fail_flush != 0 && flushes == fail_flush ? -1 : 0;
}

static int32_t map_journal(void *ctx, uint32_t index, uint32_t *number) {
    (void)ctx;
    if(index >= JOURNAL_BLOCKS)
        return -1;
    *number = JOURNAL_BASE + index;
    return 0;
}

static void init_superblock(void) {
    uint8_t *sb = block(JOURNAL_BASE);
    put_be32(sb, JBD_MAGIC_NUMBER);
    put_be32(sb + 4, JBD_SUPERBLOCK_V2);
    put_be32(sb + 8, 1);
    put_be32(sb + 0x0c, BLOCK_SIZE);
    put_be32(sb + 0x10, JOURNAL_BLOCKS);
    put_be32(sb + 0x14, 1);
    put_be32(sb + 0x18, 1);
    put_be32(sb + JSB_START, 0);
}

static void init_fs(ext3_t *fs, jbd_t *journal, int reset_disk) {
    if(reset_disk) {
        memset(disk, 0, sizeof(disk));
        memset(block(TARGET_BLOCK), 'A', BLOCK_SIZE);
        init_superblock();
        writes = flushes = fail_write = fail_flush = 0;
        _cached_block_bitmap_blk = _cached_block_bitmap_dirty = 0;
        _cached_inode_bitmap_blk = _cached_inode_bitmap_dirty = 0;
        _cached_indirect_blk = _cached_indirect_dirty = 0;
        _in_commit = 0;
    }
    memset(fs, 0, sizeof(*fs));
    fs->super.s_blocks_count = BLOCK_COUNT;
    fs->super.s_log_block_size = 2;
    fs->read_block = read_disk;
    fs->write_block = write_disk;
    fs->flush = flush_disk;
    fs->journal_txn_limit = 1024;
    check(jbd_load(journal, read_disk, write_disk, flush_disk,
            map_journal, fs) == 0);
    fs->journal = journal;
}

static void finish_case(ext3_t *fs, jbd_t *journal) {
    ext3_cache_free_all(fs);
    jbd_free(journal);
    check(_in_commit == 0);
    cases++;
}

static void recover_and_check(ext3_t *fs, jbd_t *journal,
        int expected_txns, char expected_data) {
    ext3_t recovered;
    jbd_t replay;
    uint8_t expected[BLOCK_SIZE];
    fail_write = fail_flush = 0;
    ext3_cache_free_all(fs);
    jbd_free(journal);
    fs->journal = NULL;
    init_fs(&recovered, &replay, 0);
    check(jbd_recover(&replay) == 0);
    check(replay.recovered_txns == (uint32_t)expected_txns);
    check(replay.recovered_blocks == (uint32_t)expected_txns);
    memset(expected, expected_data, sizeof(expected));
    check(memcmp(block(TARGET_BLOCK), expected, sizeof(expected)) == 0);
    check(journal_start() == 0);
    jbd_free(&replay);
    cases++;
}

static void normal_commit(void) {
    ext3_t fs;
    jbd_t journal;
    uint8_t data[BLOCK_SIZE];
    fprintf(stderr, "RUN normal\n");
    init_fs(&fs, &journal, 1);
    memset(data, 'B', sizeof(data));
    check(ext3_cache_set(&fs, TARGET_BLOCK, (char *)data) == 0);
    check(ext3_commit(&fs) == 0);
    check(memcmp(block(TARGET_BLOCK), data, sizeof(data)) == 0);
    check(journal_start() == 0);
    check(flushes == 4);
    check(fs.cache_size == 0);
    recover_and_check(&fs, &journal, 0, 'B');
}

static void commit_write_fault(uint32_t fault) {
    ext3_t fs;
    jbd_t journal;
    uint8_t data[BLOCK_SIZE];
    fprintf(stderr, "RUN write=%u\n", fault);
    init_fs(&fs, &journal, 1);
    memset(data, 'B', sizeof(data));
    check(ext3_cache_set(&fs, TARGET_BLOCK, (char *)data) == 0);
    fail_write = fault;
    check(ext3_commit(&fs) != 0);
    check(block(TARGET_BLOCK)[0] == (fault >= 6 ? 'B' : 'A'));
    recover_and_check(&fs, &journal, fault >= 5 ? 1 : 0,
            fault >= 5 ? 'B' : 'A');
}

static void commit_flush_fault(uint32_t fault) {
    ext3_t fs;
    jbd_t journal;
    uint8_t data[BLOCK_SIZE];
    int replay = fault >= 3;
    fprintf(stderr, "RUN flush=%u\n", fault);
    init_fs(&fs, &journal, 1);
    memset(data, 'B', sizeof(data));
    check(ext3_cache_set(&fs, TARGET_BLOCK, (char *)data) == 0);
    fail_flush = fault;
    check(ext3_commit(&fs) != 0);
    check(block(TARGET_BLOCK)[0] == (fault == 4 ? 'B' : 'A'));
    recover_and_check(&fs, &journal, replay, replay ? 'B' : 'A');
}

static void recovery_flush_fault(void) {
    ext3_t fs, recovered, retry_fs;
    jbd_t journal, replay, retry;
    uint8_t data[BLOCK_SIZE];
    uint32_t block_number = TARGET_BLOCK;
    char *block_data = (char *)data;
    jbd_txn_t txn;
    fprintf(stderr, "RUN recovery-flush\n");
    init_fs(&fs, &journal, 1);
    memset(data, 'B', sizeof(data));
    memset(&txn, 0, sizeof(txn));
    txn.blocks = &block_number;
    txn.datas = &block_data;
    txn.count = 1;
    check(jbd_commit(&journal, &txn) == 0);
    check(journal_start() == 1);
    check(block(TARGET_BLOCK)[0] == 'A');
    jbd_free(&journal);
    fs.journal = NULL;
    fail_flush = flushes + 1;
    init_fs(&recovered, &replay, 0);
    check(jbd_recover(&replay) != 0);
    check(block(TARGET_BLOCK)[0] == 'B');
    check(journal_start() == 1);
    jbd_free(&replay);
    fail_flush = 0;
    init_fs(&retry_fs, &retry, 0);
    check(jbd_recover(&retry) == 0);
    check(retry.recovered_txns == 1 && retry.recovered_blocks == 1);
    check(block(TARGET_BLOCK)[0] == 'B');
    check(journal_start() == 0);
    jbd_free(&retry);
    cases++;
}

static void malformed_superblock(void) {
    ext3_t fs;
    jbd_t journal, invalid;
    fprintf(stderr, "RUN malformed-superblock\n");
    init_fs(&fs, &journal, 1);
    put_be32(block(JOURNAL_BASE), 0);
    check(jbd_load(&invalid, read_disk, write_disk, flush_disk,
            map_journal, &fs) != 0);
    check(block(TARGET_BLOCK)[0] == 'A');
    finish_case(&fs, &journal);
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    normal_commit();
    for(uint32_t fault = 1; fault <= 6; fault++)
        commit_write_fault(fault);
    for(uint32_t fault = 1; fault <= 4; fault++)
        commit_flush_fault(fault);
    recovery_flush_fault();
    malformed_superblock();
    printf("EXT3_106_HOST_CRASH_PASS cases=%u assertions=%u\n", cases, checks);
    return 0;
}
