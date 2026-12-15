/*------------------------------------------------------------------------/
  /  MMCv3/SDv1/SDv2+ (in SPI mode) control module
  /-------------------------------------------------------------------------/
  /
  /  Copyright (C) 2014, ChaN, all right reserved.
  /
  / * This software is a free software and there is NO WARRANTY.
  / * No restriction on use. You can use, modify and redistribute it for
  /   personal, non-profit or commercial products UNDER YOUR RESPONSIBILITY.
  / * Redistributions of source code must retain the above copyright notice.
  /
  /-------------------------------------------------------------------------*/

//#include <SPI.h>
//#include <SoftwareSPI.h>
#include <stdint.h>
static uint8_t _MISO;
static uint8_t _MOSI;
static uint8_t _CS;
static uint8_t _SCK;
//extern SoftwareSPI softSPI; //(_SCK, _MISO, _MOSI); //, _CS);
//#define softSPI SPI1

#include <pico/stdlib.h>

#include "ff.h"
#include "diskio.h"


/* MMC/SDC socket controls  (Platform dependent) */
#define CS_LOW()    gpio_put(_CS, 0); //digitalWrite(_CS, LOW); //_LATB15 = 0 /* MMC CS = L */
#define CS_HIGH()   gpio_put(_CS, 1); //digitalWrite(_CS, HIGH); //_LATB15 = 1 /* MMC CS = H */
#define MMC_CD    true //(!_RB11)  /* Card detected   (yes:true, no:false, default:true) */
#define MMC_WP    false //(_RB10)   /* Write protected (yes:true, no:false, default:false) */

/* SPI bit rate controls */
#define FCLK_SLOW()     /* Set slow clock for card initialization (100k-400k) */
#define FCLK_FAST()     /* Set fast clock for generic read/write */



/*--------------------------------------------------------------------------

   Module Private Functions

  ---------------------------------------------------------------------------*/

/* Definitions for MMC/SDC command */
#define CMD0   (0)      /* GO_IDLE_STATE */
#define CMD1   (1)      /* SEND_OP_COND */
#define ACMD41 (41|0x80)  /* SEND_OP_COND (SDC) */
#define CMD8   (8)      /* SEND_IF_COND */
#define CMD9   (9)      /* SEND_CSD */
#define CMD10  (10)     /* SEND_CID */
#define CMD12  (12)     /* STOP_TRANSMISSION */
#define ACMD13 (13|0x80)  /* SD_STATUS (SDC) */
#define CMD16  (16)     /* SET_BLOCKLEN */
#define CMD17  (17)     /* READ_SINGLE_BLOCK */
#define CMD18  (18)     /* READ_MULTIPLE_BLOCK */
#define CMD23  (23)     /* SET_BLOCK_COUNT */
#define ACMD23 (23|0x80)  /* SET_WR_BLK_ERASE_COUNT (SDC) */
#define CMD24  (24)     /* WRITE_BLOCK */
#define CMD25  (25)     /* WRITE_MULTIPLE_BLOCK */
#define CMD41  (41)     /* SEND_OP_COND (ACMD) */
#define CMD55  (55)     /* APP_CMD */
#define CMD58  (58)     /* READ_OCR */


static volatile DSTATUS Stat = STA_NOINIT;  /* Disk status */

//static volatile UINT Timer1, Timer2;    /* 1000Hz decrement timer */

static UINT CardType;

uint8_t allff[512];

#define __OTA__
#include "../libraries/SoftwareSPI/src/spi.pio.h"
/*-----------------------------------------------------------------------*/
/* Interface Controls (Platform dependent)                               */
/*-----------------------------------------------------------------------*/
/* When the target system does not support socket power control, there   */
/* is nothing to do in these functions.                                  */
//bool spisetup = false;
#include <hardware/uart.h>


void spi_setup() {
  //spisetup=true;
  uint offset = pio_add_program(pio0, &spi_cpha0_program);
  //float divider = (float)((150000000.0+133000000.0)/2.0) / 1000000.0f;
  pio_spi_init(pio0, 0, offset, 8, 35 /*divider / 4.0f*/, false, false, _SCK, _MOSI, _MISO);
  // _MISO needs a pullup...in case there's none on the board
  gpio_pull_up(_MISO);



  //digitalWrite(_CS,HIGH);
  gpio_put(_CS, 1);

  //pinMode(_CS, OUTPUT);
  gpio_set_function(_CS, GPIO_FUNC_SIO);
  gpio_set_drive_strength(_CS, GPIO_DRIVE_STRENGTH_4MA);
  gpio_set_dir(_CS, true);

}
#include <string.h>
static void power_on (void)
{
//  softSPI.begin(true);
//  if (!spisetup) {
    spi_setup();
    memset(allff, 0xff, 512);
//  }
}

static void power_off (void)
{
  //softSPI.end();
}


void spi_write_read(uint8_t *src, uint8_t *dst, size_t len) {
    size_t tx_remain = len, rx_remain = len;
    io_rw_8 *txfifo = (io_rw_8 *) &pio0->txf[0];
    io_rw_8 *rxfifo = (io_rw_8 *) &pio0->rxf[0];
    while (tx_remain || rx_remain) {
        if (tx_remain && !pio_sm_is_tx_fifo_full(pio0, 0)) {
            if (src) {
                *txfifo = *src++;
            } else {
                *txfifo = 0;
            }
            --tx_remain;
        }
        if (rx_remain && !pio_sm_is_rx_fifo_empty(pio0, 0)) {
            if (dst) {
                *dst++ = *rxfifo;
            } else {
              *rxfifo;
            }
            --rx_remain;
        }
    }
}



/*-----------------------------------------------------------------------*/
/* SPI Transactions (Platform dependent)                                 */
/*-----------------------------------------------------------------------*/

/* Single byte SPI transaction */
static BYTE xchg_spi (BYTE dat)
{
  uint8_t ret;
  spi_write_read((uint8_t*)&dat, &ret, 1);
  return ret;
  //return softSPI.transfer(dat);
}


/* Multi-byte SPI transaction (transmit) */
static void xmit_spi_multi (
  const BYTE* buff, /* Data to be sent */
  UINT cnt      /* Number of bytes to send */
)
{
  //softSPI.transfer(buff, nullptr, cnt);
  spi_write_read((uint8_t*)buff, NULL, cnt);
}


/* Multi-byte SPI transaction (receive) */
static void rcvr_spi_multi (
  BYTE* buff,   /* Buffer to store received data */
  UINT cnt    /* Number of bytes to receive */
)
{
  //softSPI.transfer(allff, buff, cnt);
  spi_write_read((uint8_t*)allff, (uint8_t*)buff, cnt);
}



/*-----------------------------------------------------------------------*/
/* Wait for card ready                                                   */
/*-----------------------------------------------------------------------*/

static int wait_ready (void)
{
  BYTE d;
  uint32_t start = time_us_32();
  do {
    spi_write_read(allff, (uint8_t *)&d, 1); //d = softSPI.transfer(0xff);
  } while ((d != 0xff) && (time_us_32() - start < 500*1000));
  return (d == 0xFF) ? 1 : 0;
}



/*-----------------------------------------------------------------------*/
/* Deselect the card and release SPI bus                                 */
/*-----------------------------------------------------------------------*/

static void deselect (void)
{
  CS_HIGH();      /* Set CS# high */
  xchg_spi(0xFF);   /* Dummy clock (force DO hi-z for multiple slave SPI) */
}



/*-----------------------------------------------------------------------*/
/* Select the card and wait ready                                        */
/*-----------------------------------------------------------------------*/

static int select (void)  /* 1:Successful, 0:Timeout */
{
  CS_LOW();     /* Set CS# low */
  xchg_spi(0xFF);   /* Dummy clock (force DO enabled) */

  if (wait_ready()) return 1; /* Wait for card ready */

  deselect();
  return 0; /* Timeout */
}



/*-----------------------------------------------------------------------*/
/* Receive a data packet from MMC                                        */
/*-----------------------------------------------------------------------*/

static int rcvr_datablock ( /* 1:OK, 0:Failed */
  BYTE *buff,     /* Data buffer to store received data */
  UINT btr      /* Byte count (must be multiple of 4) */
)
{
  BYTE token;

  uint32_t start = time_us_32();
  do {
    token = xchg_spi(0xFF);
  } while ((token == 0xFF) && (time_us_32() - start < 100*1000));
  if (token != 0xFE) return 0;  /* If not valid data token, retutn with error */

  rcvr_spi_multi(buff, btr);    /* Receive the data block into buffer */
  xchg_spi(0xFF);         /* Discard CRC */
  xchg_spi(0xFF);

  return 1;           /* Return with success */
}



/*-----------------------------------------------------------------------*/
/* Send a data packet to MMC                                             */
/*-----------------------------------------------------------------------*/

static int xmit_datablock ( /* 1:OK, 0:Failed */
  const BYTE *buff, /* 512 byte data block to be transmitted */
  BYTE token      /* Data token */
)
{
  BYTE resp;


  if (!wait_ready()) return 0;

  xchg_spi(token);    /* Xmit a token */
  if (token != 0xFD) {  /* Not StopTran token */
    xmit_spi_multi(buff, 512);  /* Xmit the data block to the MMC */
    xchg_spi(0xFF);       /* CRC (Dummy) */
    xchg_spi(0xFF);
    resp = xchg_spi(0xFF);    /* Receive a data response */
    if ((resp & 0x1F) != 0x05) return 0;  /* If not accepted, return with error */
  }

  return 1;
}


/*-----------------------------------------------------------------------*/
/* Send a command packet to MMC                                          */
/*-----------------------------------------------------------------------*/

static BYTE send_cmd (
  BYTE cmd,   /* Command byte */
  DWORD arg   /* Argument */
)
{
  BYTE n, res;


  if (cmd & 0x80) { /* ACMD<n> is the command sequense of CMD55-CMD<n> */
    cmd &= 0x7F;
    res = send_cmd(CMD55, 0);
    if (res > 1) return res;
  }

  /* Select the card and wait for ready except to stop multiple block read */
  if (cmd != CMD12) {
    deselect();
    if (!select()) return 0xFF;
  }

  /* Send command packet */
  xchg_spi(0x40 | cmd);     /* Start + Command index */
  xchg_spi((BYTE)(arg >> 24));  /* Argument[31..24] */
  xchg_spi((BYTE)(arg >> 16));  /* Argument[23..16] */
  xchg_spi((BYTE)(arg >> 8));   /* Argument[15..8] */
  xchg_spi((BYTE)arg);      /* Argument[7..0] */
  n = 0x01;           /* Dummy CRC + Stop */
  if (cmd == CMD0) n = 0x95;    /* Valid CRC for CMD0(0) + Stop */
  if (cmd == CMD8) n = 0x87;    /* Valid CRC for CMD8(0x1AA) + Stop */
  xchg_spi(n);

  /* Receive command response */
  if (cmd == CMD12) xchg_spi(0xFF); /* Skip a stuff byte on stop to read */
  n = 10;             /* Wait for a valid response in timeout of 10 attempts */
  do {
    res = xchg_spi(0xFF);
  } while ((res & 0x80) && --n);

  return res;     /* Return with the response value */
}



/*--------------------------------------------------------------------------

   Public Functions

  ---------------------------------------------------------------------------*/


/*-----------------------------------------------------------------------*/
/* Get Disk Status                                                       */
/*-----------------------------------------------------------------------*/

DSTATUS disk_status (
  BYTE pdrv   /* Physical drive nmuber (0) */
)
{
  if (pdrv != 0) return STA_NOINIT; /* Supports only single drive */

  return Stat;
}



/*-----------------------------------------------------------------------*/
/* Initialize Disk Drive                                                 */
/*-----------------------------------------------------------------------*/

DSTATUS disk_initialize (
  BYTE pdrv   /* Physical drive nmuber (0) */
)
{
  BYTE n, /*cmd,*/ ty, ocr[4];

    uint8_t *__SDPINOUT__ = (uint8_t *)(XIP_BASE + 0x3000 - 0x10 - 0x4);
    _SCK = __SDPINOUT__[0];
    _MOSI = __SDPINOUT__[1];
    _MISO = __SDPINOUT__[2];
    _CS = __SDPINOUT__[3];
    if ((_MISO == _MOSI) || (_MISO == _CS) || (_MISO == _SCK) || (_MOSI == _CS) || (_MOSI == _SCK) || (_CS == _SCK) ||
        (_MISO > 47) || (_MOSI > 47) || (_CS > 47) || (_SCK > 47)) {
        return STA_NOINIT; // Illegal pins
    }

  if (pdrv != 0) return STA_NOINIT; /* Supports only single drive */
  if (Stat & STA_NODISK) return Stat; /* No card in the socket */

  power_on(); //softSPI.begin(false);
  
  //digitalWrite(_CS,HIGH);
  gpio_put(_CS, 1);

  //pinMode(_CS, OUTPUT);
  gpio_set_function(_CS, GPIO_FUNC_SIO);
  gpio_set_drive_strength(_CS, GPIO_DRIVE_STRENGTH_4MA);
  gpio_set_dir(_CS, true);

  //power_on();             /* Initialize memory card interface */
  FCLK_SLOW();
  for (n = 10; n; n--) xchg_spi(0xFF);  /* 80 dummy clocks */

  ty = 0;
  if (send_cmd(CMD0, 0) == 1) {     /* Enter Idle state */
    uint32_t start = time_us_32();
    //Timer1 = 1000;            /* Initialization timeout of 1000 msec */
    if (send_cmd(CMD8, 0x1AA) == 1) { /* SDv2? */
      for (n = 0; n < 4; n++) ocr[n] = xchg_spi(0xFF);      /* Get trailing return value of R7 resp */
      if (ocr[2] == 0x01 && ocr[3] == 0xAA) {       /* The card can work at vdd range of 2.7-3.6V */
        while ((time_us_32() - start < 1000*1000) && send_cmd(ACMD41, 0x40000000)); /* Wait for leaving idle state (ACMD41 with HCS bit) */
        if ((time_us_32() - start < 1000*1000) && send_cmd(CMD58, 0) == 0) {      /* Check CCS bit in the OCR */
          for (n = 0; n < 4; n++) ocr[n] = xchg_spi(0xFF);
          ty = (ocr[0] & 0x40) ? CT_SD2 | CT_BLOCK : CT_SD2; /* SDv2+ */
        }
      }
    } 
#if 0
    else {              /* SDv1 or MMCv3 */
      if (send_cmd(ACMD41, 0) <= 1)   {
        ty = CT_SD1; cmd = ACMD41;  /* SDv1 */
      } else {
        ty = CT_MMC; cmd = CMD1;  /* MMCv3 */
      }
      while ((time_us_32() - start < 1000*1000) && send_cmd(cmd, 0));   /* Wait for leaving idle state */
      if (!(time_us_32() - start < 1000*1000) || send_cmd(CMD16, 512) != 0) ty = 0; /* Set read/write block length to 512 */
    }
#endif
  }
  CardType = ty;
  deselect();

  if (ty) {   /* Function succeded */
    Stat &= ~STA_NOINIT;  /* Clear STA_NOINIT */
    FCLK_FAST();
  } else {    /* Function failed */
    Stat |= STA_NOINIT;
    power_off();  /* Deinitialize interface */
  }

  return Stat;
}



/*-----------------------------------------------------------------------*/
/* Read Sector(s)                                                        */
/*-----------------------------------------------------------------------*/

DRESULT disk_read (
  BYTE pdrv,    /* Physical drive nmuber (0) */
  BYTE *buff,   /* Pointer to the data buffer to store read data */
  LBA_t sector, /* Start sector number (LBA) */
  UINT count    /* Sector count (1..128) */
)
{
  DWORD sect = (DWORD)sector;


  if (pdrv || !count) return RES_PARERR;
  if (Stat & STA_NOINIT) return RES_NOTRDY;

  if (!(CardType & CT_BLOCK)) sect *= 512;  /* Convert to byte address if needed */

  if (count == 1) {   /* Single block read */
    if ((send_cmd(CMD17, sect) == 0)  /* READ_SINGLE_BLOCK */
        && rcvr_datablock(buff, 512)) {
      count = 0;
    }
  }
  else {        /* Multiple block read */
    if (send_cmd(CMD18, sect) == 0) { /* READ_MULTIPLE_BLOCK */
      do {
        if (!rcvr_datablock(buff, 512)) break;
        buff += 512;
      } while (--count);
      send_cmd(CMD12, 0);       /* STOP_TRANSMISSION */
    }
  }
  deselect();

  return count ? RES_ERROR : RES_OK;
}



/*-----------------------------------------------------------------------*/
/* Write Sector(s)                                                       */
/*-----------------------------------------------------------------------*/
DRESULT disk_write (
  BYTE pdrv,        /* Physical drive nmuber (0) */
  const BYTE *buff,   /* Pointer to the data to be written */
  LBA_t sector,     /* Start sector number (LBA) */
  UINT count        /* Sector count (1..128) */
)
{
  DWORD sect = (DWORD)sector;


  if (pdrv || !count) return RES_PARERR;
  if (Stat & STA_NOINIT) return RES_NOTRDY;
  if (Stat & STA_PROTECT) return RES_WRPRT;

  if (!(CardType & CT_BLOCK)) sect *= 512;  /* Convert to byte address if needed */

  if (count == 1) {   /* Single block write */
    if ((send_cmd(CMD24, sect) == 0)  /* WRITE_BLOCK */
        && xmit_datablock(buff, 0xFE)) {
      count = 0;
    }
  }
  else {        /* Multiple block write */
    if (CardType & CT_SDC) send_cmd(ACMD23, count);
    if (send_cmd(CMD25, sect) == 0) { /* WRITE_MULTIPLE_BLOCK */
      do {
        if (!xmit_datablock(buff, 0xFC)) break;
        buff += 512;
      } while (--count);
      if (!xmit_datablock(0, 0xFD)) count = 1;  /* STOP_TRAN token */
    }
  }
  deselect();

  return count ? RES_ERROR : RES_OK;
}



/*-----------------------------------------------------------------------*/
/* Miscellaneous Functions                                               */
/*-----------------------------------------------------------------------*/
DRESULT disk_ioctl (
  BYTE pdrv,    /* Physical drive nmuber (0) */
  BYTE cmd,   /* Control code */
  void *buff    /* Buffer to send/receive data block */
)
{
  DRESULT res;
  BYTE n, csd[16];// ,*ptr = (BYTE *)buff;
  DWORD csz;


  if (pdrv) return RES_PARERR;
  if (Stat & STA_NOINIT) return RES_NOTRDY;

  res = RES_ERROR;
  switch (cmd) {
    case CTRL_SYNC :  /* Flush write-back cache, Wait for end of internal process */
      if (select()) res = RES_OK;
      break;

    case GET_SECTOR_COUNT : /* Get number of sectors on the disk (WORD) */
      if ((send_cmd(CMD9, 0) == 0) && rcvr_datablock(csd, 16)) {
        if ((csd[0] >> 6) == 1) { /* SDv2? */
          csz = csd[9] + ((WORD)csd[8] << 8) + ((DWORD)(csd[7] & 63) << 16) + 1;
          *(LBA_t*)buff = csz << 10;
        } 
#if 0
        else {          /* SDv1 or MMCv3 */
          n = (csd[5] & 15) + ((csd[10] & 128) >> 7) + ((csd[9] & 3) << 1) + 2;
          csz = (csd[8] >> 6) + ((WORD)csd[7] << 2) + ((WORD)(csd[6] & 3) << 10) + 1;
          *(LBA_t*)buff = csz << (n - 9);
        }
#endif
        res = RES_OK;
      }
      break;

    case GET_BLOCK_SIZE : /* Get erase block size in unit of sectors (DWORD) */
      if (CardType & CT_SD2) {  /* SDv2+? */
        if (send_cmd(ACMD13, 0) == 0) {   /* Read SD status */
          xchg_spi(0xFF);
          if (rcvr_datablock(csd, 16)) {        /* Read partial block */
            for (n = 64 - 16; n; n--) xchg_spi(0xFF); /* Purge trailing data */
            *(DWORD*)buff = 16UL << (csd[10] >> 4);
            res = RES_OK;
          }
        }
      }
#if 0
      else {          /* SDv1 or MMCv3 */
        if ((send_cmd(CMD9, 0) == 0) && rcvr_datablock(csd, 16)) {  /* Read CSD */
          if (CardType & CT_SD1) {  /* SDv1 */
            *(DWORD*)buff = (((csd[10] & 63) << 1) + ((WORD)(csd[11] & 128) >> 7) + 1) << ((csd[13] >> 6) - 1);
          } else {          /* MMCv3 */
            *(DWORD*)buff = ((WORD)((csd[10] & 124) >> 2) + 1) * (((csd[11] & 3) << 3) + ((csd[11] & 224) >> 5) + 1);
          }
          res = RES_OK;
        }
      }
#endif
      break;
#if 0
    case MMC_GET_TYPE :   /* Get card type flags (1 byte) */
      *ptr = CardType;
      res = RES_OK;
      break;

    case MMC_GET_CSD :  /* Receive CSD as a data block (16 bytes) */
      if ((send_cmd(CMD9, 0) == 0)  /* READ_CSD */
          && rcvr_datablock((BYTE *)buff, 16))
        res = RES_OK;
      break;

    case MMC_GET_CID :  /* Receive CID as a data block (16 bytes) */
      if ((send_cmd(CMD10, 0) == 0) /* READ_CID */
          && rcvr_datablock((BYTE *)buff, 16))
        res = RES_OK;
      break;

    case MMC_GET_OCR :  /* Receive OCR as an R3 resp (4 bytes) */
      if (send_cmd(CMD58, 0) == 0) {  /* READ_OCR */
        for (n = 0; n < 4; n++)
          *((BYTE*)buff + n) = xchg_spi(0xFF);
        res = RES_OK;
      }
      break;

    case MMC_GET_SDSTAT : /* Receive SD statsu as a data block (64 bytes) */
      if ((CardType & CT_SD2) && send_cmd(ACMD13, 0) == 0) {  /* SD_STATUS */
        xchg_spi(0xFF);
        if (rcvr_datablock((BYTE *)buff, 64)) res = RES_OK;
      }
      break;
#endif
    //  case CTRL_POWER_OFF : /* Power off */
    //power_off();
    //    Stat |= STA_NOINIT;
    //    res = RES_OK;
    //break;

    default:
      res = RES_PARERR;
  }

  deselect();

  return res;
}
