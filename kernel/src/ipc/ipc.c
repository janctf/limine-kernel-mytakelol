#include "ipc.h"
#include "kmalloc/kmalloc.h"
#include <stdbool.h>
struct file_buffer* create_file_buffer(){
	struct file_buffer* fbuf = (struct file_buffer*)kmalloc(sizeof(struct file_buffer));
	if(fbuf == 0 || fbuf == NULL){
		return NULL;
	}
	char* buffer = (char*)kmalloc(FILE_BUF_SIZE);
	if(buffer == NULL || buffer == 0){
		kfree((void*)fbuf);
		return NULL;
	}
	fbuf->buffer = buffer;
	fbuf->reader_index = 0;
	fbuf->writer_index = 0;
	return fbuf;

}

void free_file_buffer(struct file_buffer* fbuf){
	kfree(fbuf->buffer);
	kfree(fbuf);
	return;
}

struct file_handle* create_file_handle(struct file_buffer* fbuf,enum file_role role,uint64_t owner_tid){
	struct file_handle* fh = (struct file_handle*)kmalloc(sizeof(struct file_handle));

	fh->file_buf = fbuf;
	fh->owner_tid = owner_tid;
	fh->role = role;
	return fh;
}

void free_file_handle(struct file_handle* fh){
	free_file_buffer(fh->file_buf);
	kfree(fh);
	return;
}


void reassign_owner(struct file_handle* fh, uint64_t tid){
	fh->owner_tid = tid;
	return;
}

///Codes
///0 Sucess
///-1 not premitted; not owner
///-2 Reader can't write
///-3 Buffer full, try again later
int write_c(char* c, struct file_handle* fh, uint64_t sender_tid){
	bool is_empty = (fh->file_buf->writer_index == fh->file_buf->reader_index);
	bool is_full = ((fh->file_buf->writer_index - fh->file_buf->reader_index) == FILE_BUF_SIZE);


	if(fh->owner_tid != sender_tid)
		return -1;

	if(fh->role == READER){
		return -2;
	}

	if(is_full){
		return -3;
	}

	fh->file_buf->buffer[fh->file_buf->writer_index % FILE_BUF_SIZE] = *c;
	(fh->file_buf->writer_index)++;
	return 0;
}

///Codes:
///0 Success
///-1 Not permitted; Not owner
///-2 Writer can't read
///-3 Buffer empty, Try again later
int read_c(struct file_handle* fh, uint64_t sender_tid, char* out){

	bool is_empty = (fh->file_buf->writer_index == fh->file_buf->reader_index);
	bool is_full = ((fh->file_buf->writer_index - fh->file_buf->reader_index) == FILE_BUF_SIZE);

	if(fh->owner_tid != sender_tid){
		return -1;
	}
	if(fh->role == WRITER){
		return -2;
	}
	if(is_empty){
		return -3;
	}
	
	*out = fh->file_buf->buffer[fh->file_buf->reader_index % FILE_BUF_SIZE];
	(fh->file_buf->reader_index)++;
	return 0;


}
