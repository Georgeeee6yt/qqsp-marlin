#pragma once
#include "ff.h"
typedef BYTE DSTATUS; typedef enum {RES_OK=0,RES_ERROR,RES_WRPRT,RES_NOTRDY,RES_PARERR} DRESULT;
#define STA_NOINIT 1
#define STA_PROTECT 4
#define CTRL_SYNC 0
#define GET_SECTOR_COUNT 1
#define GET_SECTOR_SIZE 2
#define GET_BLOCK_SIZE 3
#define CTRL_TRIM 4
DSTATUS disk_initialize(BYTE);DSTATUS disk_status(BYTE);
DRESULT disk_read(BYTE,BYTE*,LBA_t,UINT);DRESULT disk_write(BYTE,const BYTE*,LBA_t,UINT);DRESULT disk_ioctl(BYTE,BYTE,void*);
