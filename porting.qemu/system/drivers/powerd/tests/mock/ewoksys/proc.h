#ifndef MOCK_PROC_H
#define MOCK_PROC_H
typedef struct { int uid; } procinfo_t;
int proc_info(int, procinfo_t*);
#endif
