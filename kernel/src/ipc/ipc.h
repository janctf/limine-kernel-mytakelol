#ifndef IPC_H
#define IPC_H
#include <stddef.h>
#include <stdint.h>
enum file_role {
	WRITER,
	READER
};
#define FILE_BUF_SIZE 4096
struct file_buffer {
	char* buffer;
	size_t buf_len;

	uint64_t writer_index;
	uint64_t reader_index;
};

struct file_handle {
	struct file_buffer* file_buf;
	enum file_role role;
	uint64_t owner_tid;

};


#endif
