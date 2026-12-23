#include "mks_wifi_sd.h"
#include "../../lcd/tft/qqs/qqs_wifi_diag.h"

#include "../../MarlinCore.h"
#include "../../lcd/marlinui.h"
#include "../../libs/fatfs/ff.h"
#include "../../libs/buzzer.h"  
#include "../temperature.h"
#include "../../libs/fatfs/fatfs_shared.h"
#include "../../libs/fatfs/diskio.h"

#ifdef MKS_WIFI

#ifdef STM32F4
#include "uart.h"
#include "mks_wifi_hal_f4.h"
#endif

#ifdef STM32F1
#include "mks_wifi_hal_f1.h"

#ifndef MAPLE_STM32F1
#include "uart.h"
#endif

#endif

#if ENABLED(TFT_480x320) || ENABLED(TFT_480x320_SPI)
#include "mks_wifi_ui.h"
#endif

volatile uint8_t *file_buff=shared_mem;
volatile uint8_t *file_buff_pos;
volatile uint16_t file_data_size;

extern volatile uint8_t *buff;
extern volatile uint8_t buffer_ready;
extern volatile uint8_t dma_stopped;

extern volatile uint8_t *dma_buff[2];
extern volatile uint8_t dma_buff_index;

FIL upload_file;

void mks_wifi_sd_ls(void){
    res = f_opendir((DIR*)&dir, "0:");                       /* Open the directory */
    if (res == FR_OK) {
        for (;;) {
            res = f_readdir((DIR*)&dir,(FILINFO*) &fno);                   /* Read a directory item */
            if (res != FR_OK || fno.fname[0] == 0) break;  /* Break on error or end of dir */
                DEBUG("%s\n", fno.fname);
            }
       }else{
          ERROR("Opendir error %d",res);
      }
   f_closedir((DIR*)&dir);
}

uint8_t mks_wifi_sd_init(void){
   card.release();
   DEBUG("Card release");
   res = f_mount((FATFS *)&FATFS_Obj, "0", 1);
   DEBUG("SD init result:%d",res);
   return (uint8_t)res;
}

void mks_wifi_sd_deinit(void){
   DEBUG("Unmount SD");
   f_mount(0, "", 1);
   
   mks_wifi_hw_deinit_sd();
   wd_reset();
   card.release();
   
   DEBUG("Marlin mount");
   card.mount();
};

void sd_delete_file(char *filename){
   mks_wifi_sd_init();
   DEBUG("Remove %s",filename);
   f_unlink(filename);
   mks_wifi_sd_deinit();
}

/*
Ищет файл filename и возвращает 8.3 имя в dosfilename
Возвращаемое значение 1 если нашлось, 0 если нет
*/

uint8_t get_dos_filename(char *filename, char* dosfilename){
    uint8_t ret_val=0;
   
   mks_wifi_sd_init();

    res = f_opendir((DIR*)&dir, "0:");                       /* Open the directory */
    
    if (res == FR_OK) {
        for (;;) {
            res = f_readdir((DIR*)&dir, (FILINFO*)&fno);                   /* Read a directory item */
            if (res != FR_OK || fno.fname[0] == 0) break;  /* Break on error or end of dir */
            
            if(!strcmp((char *)fno.fname,filename)){
               DEBUG("Found %s %s\n", fno.fname, fno.altname);
               strncpy(dosfilename,(char *)fno.altname,13);
               ret_val = 1;
            }
                
            }
       }else{
          ERROR("Opendir error %d",res);
      }
   f_closedir((DIR*)&dir);

   mks_wifi_sd_deinit();

   return ret_val;
}



// v3.4.6: a failed upload has to stop the module too. It cannot hear us at the transfer speed and went on sending
// the whole file (the web page then said "saved"); restart it, as was done for a timeout only.
static void esp_restart() {
   WRITE(MKS_WIFI_IO_RST, LOW);
   delay(200);
   WRITE(MKS_WIFI_IO_RST, HIGH);
}

// v3.4.5: words to a QQS1.12+ module (it polls with "M2012 H"), raw at 115200: "QQSU4" / "QQSU2" = this upload's
// speed. v3.4.6 (GPT R1 F01, F02): "QQSUA" = a result will follow; "QQSUK" = saved on the card and the card is
// mounted again, "QQSUE" = not saved, "QQSUB" = busy, not started. v3.4.7: "QQSUN" = not saved, no room on the card.
static void esp_word(const char c) {
   if (!qqs_wdiag.hs_req) return;
   char b[] = "QQSU?\n";
   b[4] = c;
   MYSERIAL2.write(b);
   MYSERIAL2.flush();
}

void mks_wifi_refuse_upload(const char c) {
   if (qqs_wdiag.hs_req) esp_word(c); else esp_restart();   // an older module would send the whole file regardless
}

#define UPLOAD_TMP "0:/UPLOAD.TMP"   // v3.4.6 (GPT R1 F04): renamed once complete; a cut-off upload leaves nothing printable

namespace qqs { void upload_no_room(const bool early); }   // qqs_ui.cpp: says so on the screen

// v3.4.7: is there room for size bytes? Asked after UPLOAD.TMP was opened, so what a cut-off upload left is free again (a
// file of the same name is not counted: it stays until the new one is complete). The card's own count (FSInfo) is believed
// when it says yes. When it says no or is not there, the FAT is counted: a count that is too low must not refuse a file.
// Any doubt = yes, the writes find out. Not with SysTick off (millis), not at the transfer speed.
static bool card_has_room(const uint32_t size) {
   FATFS * const fs = (FATFS *)&FATFS_Obj;
   const uint32_t clus = uint32_t(fs->csize) * 512UL, need = size / clus + (size % clus ? 1 : 0) + 1;   // 1: the folder may grow
   if (fs->free_clst <= fs->n_fatent - 2 && fs->free_clst >= need) return true;
   if (fs->fs_type != FS_FAT16 && fs->fs_type != FS_FAT32) return true;
   if (f_sync((FIL *)&upload_file) != FR_OK) return true;   // FatFs's own changes to the card first
   const uint32_t t0 = millis(), per = fs->fs_type == FS_FAT32 ? 128 : 256;   // entries in a sector
   uint32_t left = fs->n_fatent, n = 0;
   uint8_t * const b = (uint8_t *)file_buff;                // nothing received yet
   for (uint32_t sect = fs->fatbase; left;) {
      const uint32_t sects = _MIN((left + per - 1) / per, uint32_t(FILE_BUFFER_SIZE) / 512), ent = _MIN(left, sects * per);
      if (disk_read(fs->pdrv, b, sect, sects) != RES_OK || millis() - t0 > 5000) return true;
      if (per == 128) { for (uint32_t i = 0; i < ent; i++) if (!(((uint32_t *)b)[i] & 0x0FFFFFFFUL)) n++; }
      else            { for (uint32_t i = 0; i < ent; i++) if (!((uint16_t *)b)[i]) n++; }
      sect += sects; left -= ent;
      TERN_(USE_WATCHDOG, wd_reset());
   }
   fs->free_clst = n;                                       // counted once: written to the card with the next change
   fs->fsi_flag |= 1;
   return n >= need;
}

// QQS-Pro: the upload turns both heaters off; every way out (also the early ones) gives them back and
// lets the module send again. Before v3.2.20 a failed mount / open left the heaters at 0 and IO4 high.
static void upload_leave(const int16_t bed, const int16_t e0) {
   WRITE(MKS_WIFI_IO4, LOW); //Включить передачу от ESP
   #if HAS_THERMAL_PROTECTION
     thermalManager.qqs_tr_reset();   // v3.4.5: heat up again as "first heating"
   #endif
   thermalManager.setTargetBed(bed);
   thermalManager.setTargetHotend(e0, 0);
   thermalManager.task();     // PWM back on now, not at the next idle()
   qqs_wdiag.up_end_ms = millis() | 1;
   DEBUG("Restore thermal settings E0:%d Bed:%d", e0, bed);
}

void mks_wifi_start_file_upload(ESP_PROTOC_FRAME *packet){
   UINT bytes_writen=0;
	uint32_t file_size, file_inc_size, file_size_writen;

   uint16_t in_sector;
   uint16_t last_sector;

   uint32_t dma_timeout;
   uint16_t data_size;
   int16_t save_bed,save_e0;

   uint32_t data_to_write=0;
   uint8_t *data_packet;
   char file_name[100];

   // v3.4.6 (GPT R1 F03): "0:/" + name + NUL has to fit; checked before anything is touched
   if (packet->dataLen < 6 || packet->dataLen - 5 > sizeof(file_name) - 4) {
      ui.set_status((const char *)"File name too long",true);
      mks_wifi_refuse_upload('E');
      return;
   }

   WRITE(MKS_WIFI_IO4, HIGH); //Остановить передачу от ESP

   // v3.4.5: this upload's speed, decided here and told to the module (qqs_wifi_diag.h). Still at 115200;
   // flush() returns once the bytes are out, long before the port is reset for the transfer below.
   qqs_wdiag.up_hs = qqs_wdiag.hs_req && !qqs_wdiag.hs_bad;
   esp_word('A');
   const bool late_speed = qqs_wdiag.hs_req == 2;   // v3.4.7: told below, once the card is ready for the file
   if (!late_speed) esp_word(qqs_wdiag.up_hs ? '4' : '2');

   dma_buff[0] = file_buff+FILE_BUFFER_SIZE;
   dma_buff[1] = file_buff+FILE_BUFFER_SIZE+ESP_PACKET_SIZE;

   save_bed=thermalManager.degTargetBed();
   save_e0=thermalManager.degTargetHotend(0);
   
   DEBUG("Saved target temp E0 %d Bed %d",save_e0,save_bed);
   
   // v3.4.5: heaters off right now. setTarget + task() was not enough: task() returns early when no new
   // temperature sample is ready, leaving the PWM (and the runaway check) as they were for the whole upload.
   thermalManager.disable_all_heaters();
   #if HAS_THERMAL_PROTECTION
     thermalManager.qqs_tr_reset();
   #endif
 	//Установить имя файла. Смещение на 3 байта, чтобы добавить путь к диску
   file_name[0]='0';
   file_name[1]=':';
   file_name[2]='/';

   memcpy((uint8_t *)file_name+3,(uint8_t *)&packet->data[5],(packet->dataLen - 5));
   file_name[packet->dataLen - 5 + 3] = 0; 

   file_size=(packet->data[4] << 24) | (packet->data[3] << 16) | (packet->data[2] << 8) | packet->data[1];
   DEBUG("Start file %s size %d",file_name,file_size);
   qqs_wdiag.up_count++;
   strncpy(qqs_wdiag.up_name, file_name + 3, sizeof(qqs_wdiag.up_name) - 1);
   qqs_wdiag.up_name[sizeof(qqs_wdiag.up_name) - 1] = 0;
   qqs_wdiag.up_size = file_size;
   qqs_wdiag.up_recv = qqs_wdiag.up_written = qqs_wdiag.up_pk = qqs_wdiag.up_last_sector = 0;
   qqs_wdiag.up_reason = '?'; qqs_wdiag.up_cndtr = 0; qqs_wdiag.up_sr = 0; qqs_wdiag.up_io4 = 0;
   memset(qqs_wdiag.up_first, 0, sizeof(qqs_wdiag.up_first));
   char fail_reason = 'T';
   bool ended = false;           // the module sent its last packet (and is back at 115200)
   uint32_t pk_count = 0;
   
   //Отмонтировать SD от Marlin, Монтировать FATFs 
   if(mks_wifi_sd_init()){
      qqs_wdiag.up_reason = 'M';
      ERROR("Error SD mount");
      ui.set_status((const char *)"Error SD mount",true);
      if (late_speed) esp_word('E'); else esp_restart();
      ui.update();
      mks_wifi_sd_deinit();
      upload_leave(save_bed, save_e0);
      return;
   }
   
   DEBUG("Open file");
   //открыть файл для записи
   res=f_open((FIL *)&upload_file,UPLOAD_TMP,FA_CREATE_ALWAYS | FA_WRITE);
   if(res){
      qqs_wdiag.up_reason = 'F';
      ERROR("File open error %d",res);
      ui.set_status((const char *)"File open error",true);
      if (late_speed) esp_word('E'); else esp_restart();
      ui.update();
      mks_wifi_sd_deinit();
      upload_leave(save_bed, save_e0);
      return;
   }

   if (late_speed) {
      if (!card_has_room(file_size)) {
         qqs_wdiag.up_reason = 'N';
         f_close((FIL *)&upload_file);
         f_unlink(UPLOAD_TMP);
         esp_word('N');
         mks_wifi_sd_deinit();
         upload_leave(save_bed, save_e0);
         qqs::upload_no_room(true);
         return;
      }
      esp_word(qqs_wdiag.up_hs ? '4' : '2');
   }

   #if ENABLED(TFT_480x320) || ENABLED(TFT_480x320_SPI)
      #ifdef SHOW_PROGRESS
      mks_update_status(file_name+3,0,file_size);
      #else
      mks_upload_screen();
      #endif
   #endif   

   dma_buff_index=0;
   file_inc_size=0; //Счетчик принятых данных, для записи в файл
   file_size_writen = 0; //Счетчик записанных в файл данных
   file_data_size = 0;
   dma_timeout = DMA_TIMEOUT; //Тайм-аут, на случай если передача зависла.
   last_sector = 0;
   buffer_ready = 0;
   dma_stopped = 0;     // v3.4.6: a 2 left by a failed upload made every later one fail on its first packet
   
// delay(200);	
   mks_wifi_empty_uart();
   mks_wifi_hw_prepare((unsigned int)dma_buff[dma_buff_index],ESP_PACKET_SIZE);

   TERN_(USE_WATCHDOG, wd_reset());
   
   DEBUG("DMA1 buff: %0X", dma_buff[0]);
   DEBUG("DMA2 buff: %0X", dma_buff[1]);
   DEBUG("File buff: %0X size %d (%0X)", file_buff, FILE_BUFFER_SIZE, FILE_BUFFER_SIZE);


   #if PIN_EXISTS(FAN1)
    OUT_WRITE(FAN1_PIN,HIGH);  // FB4S: hotend fan on during upload (QQS-Pro has no FAN1)
   #endif
   OUT_WRITE(HEATER_0_PIN,LOW);
   OUT_WRITE(HEATER_BED_PIN,LOW);

   #if HOTENDS == 2
      OUT_WRITE(HEATER_1_PIN,LOW);
   #endif

   data_packet = 0;
   buffer_ready = 0;

   WRITE(MKS_WIFI_IO4, LOW); 

   while(--dma_timeout > 0){

      if(buffer_ready > 0){
         
         if(data_packet != buff){
            data_packet = (uint8_t *)buff;
         }else{
            DEBUG("Change");
            if(dma_buff_index){
               data_packet = (uint8_t *)dma_buff[1];
            }else{
               data_packet = (uint8_t *)dma_buff[0];
            }
         }


         if(!pk_count) memcpy(qqs_wdiag.up_first, data_packet, 8);
         ++pk_count;
         if(*data_packet != ESP_PROTOC_HEAD){
            ERROR("Wrong packet head %0X at %0X", *data_packet, data_packet);
            // v3.4.6: "QQSX" = the module (QQS1.12_261223+) gave up: the browser went away. Not a line error.
            fail_reason = memcmp(data_packet, "QQSX", 4) ? 'H' : 'A';
            break;
         }

         // v3.4.6 (GPT R1 F05): the whole packet is checked before its length is used, and every number must be
         // the next one (a repeated or older packet passed before). Read now: a third packet can reuse this buffer
         // while the card is being written.
         data_size = (*(data_packet+3) << 8) | *(data_packet+2);
         if(*(data_packet+1) != ESP_TYPE_FILE_FRAGMENT || data_size < 4 || data_size > ESP_PACKET_SIZE - 5
            || *(data_packet+4+data_size) != ESP_PROTOC_TAIL){
            fail_reason = 'H';
            break;
         }
         data_size -= 4; //4 байта с номером сегмента и флагами
         bool last_packet = *(data_packet+7) == 0x80;

         in_sector = (*(data_packet+5) << 8) | *(data_packet+4);
         
         if(in_sector != uint16_t(pk_count - 1)){
            ERROR("IN Sec: %d Prev sec: %d",in_sector,last_sector);
            fail_reason = 'S';
            dma_stopped = 2;
            break;
         }else{
            last_sector=in_sector;
         }

         memcpy((uint8_t *)file_buff+file_data_size,(uint8_t*)(data_packet+8),data_size);
         file_data_size+=data_size;

         //Если буфер полон и писать некуда, запись в файл
         if((file_data_size + ESP_PACKET_SIZE) > FILE_BUFFER_SIZE){
            data_to_write = file_data_size / 512;
            data_to_write = data_to_write * 512;

            file_inc_size += data_to_write; 
            DEBUG("%d [%d]Save %d bytes (%d of %d) ",buffer_ready,in_sector,data_to_write,file_inc_size,file_size);
            
            res=f_write((FIL *)&upload_file,(uint8_t*)file_buff,data_to_write,&bytes_writen);
            if(res || bytes_writen != data_to_write){   // v3.4.6: fewer bytes = the card is full
               ERROR("Write err %d",res);
               fail_reason = res ? 'W' : 'N';
               break;
            }

            // v3.4.7 (George): the folder entry gets its first cluster now, not only at f_close(). After a power cut half
            // way UPLOAD.TMP was 0 KB with no cluster: nothing could free what had been written (qqs_tools/powercut_test)
            if(file_size_writen == 0 && (res = f_sync((FIL *)&upload_file)) != FR_OK){
               ERROR("Sync err %d",res);
               fail_reason = 'W';
               break;
            }

            file_size_writen+=bytes_writen;
            file_data_size -= data_to_write;
            
            memcpy((uint8_t *)file_buff,(uint8_t *)(file_buff+data_to_write),file_data_size);
         }

         if(in_sector == 0){
            if(data_size == file_size){
               DEBUG("1-packet file");
               last_packet = true;
            }
         }

         if(last_packet){ //Последний пакет с данными
            ended = true;
            WRITE(MKS_WIFI_IO4, HIGH); //Остановить передачу от ESP
            DEBUG("Last packet");

            if(file_data_size != 0 ){
               file_inc_size += file_data_size; 

               DEBUG("Save last %d bytes from buffer (%d of %d) ",file_data_size,file_inc_size,file_size);
               res=f_write((FIL *)&upload_file,(uint8_t*)file_buff,file_data_size,&bytes_writen);
               if(res || bytes_writen != file_data_size){   // v3.4.7: here too
                  ERROR("Write err %d",res);
                  fail_reason = res ? 'W' : 'N';
                  break;
               }
               file_size_writen+=bytes_writen;
            }

            break;
         }

         // v3.4.6: the DMA interrupt counts up; one landing inside the count down got lost, and its packet with it
         __disable_irq();
         if(buffer_ready > 0) --buffer_ready;
         __enable_irq();

         if((buffer_ready == 0) && (dma_stopped == 1)){
               DEBUG("Start");
               mks_wifi_empty_uart();
               WRITE(MKS_WIFI_IO4, LOW);
               dma_stopped=0;
         }

         if(dma_stopped == 2){
            break;
         }

         dma_timeout = DMA_TIMEOUT;
      }else{
         TERN_(USE_WATCHDOG, wd_reset());
      }
   }
   
   // QQS diagnostics: where the DMA stood, USART errors, flow-control pin
   qqs_wdiag.up_cndtr = DMA1_Channel5->CNDTR;
   qqs_wdiag.up_sr = USART1->SR;
   qqs_wdiag.up_io4 = READ(MKS_WIFI_IO4);
   if (!pk_count) memcpy(qqs_wdiag.up_first, (const void *)dma_buff[dma_buff_index], 8);   // partial packet, if any
   if (dma_stopped == 2 && fail_reason == 'T') fail_reason = 'E';
   qqs_wdiag.up_pk = pk_count;
   qqs_wdiag.up_last_sector = last_sector;

   mks_wifi_hw_restore();   
   
   // v3.4.6: not when it stopped by itself: after its last packet it hears the result word
   if(!ended && fail_reason != 'A') esp_restart();
   
   //Выключить DMA
   mks_wifi_disable_dma();

   MYSERIAL2.begin(BAUDRATE_2);
   
   TERN_(USE_WATCHDOG, wd_reset());
   
   res = f_close((FIL *)&upload_file);
   DEBUG("File closed");
   // v3.4.6 (GPT R1 F04): the name appears on the card only once everything is written and closed; a file of that
   // name stays untouched until then
   bool saved = !res && file_size == file_inc_size && file_size == file_size_writen;
   if (ended && res) fail_reason = 'C';
   if (saved) {
     f_unlink(file_name);
     saved = f_rename(UPLOAD_TMP, file_name) == FR_OK;
     if (!saved) fail_reason = 'C';                 // GPT R3 F04: the complete UPLOAD.TMP stays, it can be renamed on a PC
   }
   else f_unlink(UPLOAD_TMP);

   qqs_wdiag.up_recv = file_inc_size;
   qqs_wdiag.up_written = file_size_writen;
   if(saved){
         qqs_wdiag.up_reason = 'O';
         TERN_(USE_WATCHDOG, wd_reset());
         mks_wifi_sd_deinit();
         DEBUG("Remount SD");
         if (!card.isMounted()) card.mount();
         const bool mounted = card.isMounted();       // GPT R3 F01: 'K' also means the card can be used
         esp_word(mounted ? 'K' : 'E');

         #if ENABLED(TFT_480x320) || ENABLED(TFT_480x320_SPI)
         mks_end_transmit();
         #endif
         ui.set_status(mounted ? (const char *)"Upload done" : (const char *)"File saved, but no SD card",true);
         DEBUG("Upload ok");
         BUZZ(1000,260);

         if(!strcmp(file_name,"0:/Robin_Nano35.bin")){
            TERN_(USE_WATCHDOG, wd_reset());
            DEBUG("Firmware found, reboot");
            safe_delay(1000);
            mks_wifi_sys_rst();
            
         }
   }else{
         TERN_(USE_WATCHDOG, wd_reset());
         #if ENABLED(TFT_480x320) || ENABLED(TFT_480x320_SPI)
         mks_end_transmit();
         #endif
         qqs_wdiag.up_reason = (fail_reason == 'T' && dma_timeout) ? 'Z' : fail_reason;
         // v3.4.5: back to 2 Mbps until the next power-up. v3.4.6: not when the sender stopped ('A', or a timeout after good
         // packets). v3.4.7: only for what a bad line can do; the card (full, write error, naming) is no reason
         if (qqs_wdiag.up_hs && (fail_reason == 'H' || fail_reason == 'S' || fail_reason == 'E' || (fail_reason == 'T' && !pk_count))) qqs_wdiag.hs_bad = 1;
         if (fail_reason == 'N') qqs::upload_no_room(false);
         else {
           char m[52];
           sprintf(m, "Upload failed %c%s pk%lu %lu/%luKB", qqs_wdiag.up_reason, qqs_wdiag.up_hs ? " 4M" : "", (unsigned long)pk_count,
                   (unsigned long)(file_inc_size / 1024), (unsigned long)(file_size / 1024));
           ui.set_status(m, true);
         }
         DEBUG("Upload failed! File size: %d; Recieve %d; SD write %d",file_size,file_inc_size,file_size_writen);
         TERN_(USE_WATCHDOG, wd_reset());
         mks_wifi_sd_deinit();
         DEBUG("Remount SD");
         if (ended) esp_word(fail_reason == 'N' ? 'N' : 'E');

         BUZZ(436,392);
         BUZZ(109,0);
         BUZZ(436,392);
         BUZZ(109,0);
         BUZZ(436,392);
   }

   TERN_(USE_WATCHDOG, wd_reset());
   upload_leave(save_bed, save_e0);

}


#endif