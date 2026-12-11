/* Modified by Duatic AG, 2026-12-10: acknowledge a Busy answer to an FoE read
 * and go on (ETG.1020 18.2). Licensed under the same terms as SOEM (GPL-2.0
 * with eCos exception). */
/* Modified by Duatic AG, 2026-12-10: count an FoE mailbox write as delivered
 * when the SyncManager is full after unacknowledged repeats. Licensed under the
 * same terms as SOEM (GPL-2.0 with eCos exception). */

/*
 * Licensed under the GNU General Public License version 2 with exceptions. See
 * LICENSE file in the project root for full license information
 */

/** \file
 * \brief
 * File over EtherCAT (FoE) module.
 *
 * SDO read / write and SDO service functions
 */

#include <stdio.h>
#include <string.h>
#include "osal.h"
#include "oshw.h"
#include "ethercattype.h"
#include "ethercatbase.h"
#include "ethercatmain.h"
#include "ethercatfoe.h"

#define EC_MAXFOEDATA 512

/** Size of the mailbox header plus the FoE header (opcode, reserved, 32 bit field) */
#define EC_FOEOVERHEAD 12
/** Longest wait for the slave's receive mailbox to be empty, per packet [us] */
#define EC_FOE_TIMEOUTTXM 500000
/** A write that is not acknowledged is repeated up to this many times in all */
#define EC_FOE_MAXWRITE 3
/** A receive that returns early without a mailbox (an emergency, a mailbox
 * error or an EoE fragment was consumed) is repeated up to this many times */
#define EC_FOE_MAXINTERRUPT 100
/** A slave that answers busy more often than this in a row fails the transfer */
#define EC_FOE_MAXBUSY 1000
/** Pause before a data packet is sent again after the slave answered busy [us] */
#define EC_FOE_BUSYPAUSE 1000
/** Device error code: file not found */
#define EC_FOE_ERR_NOTFOUND 0x8001

/** FOE structure.
 * Used for Read, Write, Data, Ack and Error mailbox packets.
 */
PACKED_BEGIN
typedef struct PACKED
{
   ec_mbxheadert MbxHeader;
   uint8         OpCode;
   uint8         Reserved;
   union
   {
      uint32        Password;
      uint32        PacketNumber;
      uint32        ErrorCode;
   };
   union
   {
      char          FileName[EC_MAXFOEDATA];
      uint8         Data[EC_MAXFOEDATA];
      char          ErrorText[EC_MAXFOEDATA];
   };
} ec_FOEt;
PACKED_END

/** FoE progress hook.
 *
 * @param[in]  context        = context struct
 * @param[in]     hook       = Pointer to hook function.
 * @return 1
 */
int ecx_FOEdefinehook(ecx_contextt *context, void *hook)
{
  context->FOEhook = hook;
  return 1;
}

/** Clear the result of a transfer.
 *
 * @param[out] result = Result of the transfer, may be NULL.
 */
static void ecx_FOEclearresult(ec_FOEresultt *result)
{
   if (result)
   {
      memset(result, 0, sizeof(*result));
   }
}

/** Build an FoE mailbox with a new mailbox counter, which is the session handle.
 *
 * @param[in]  context  = context struct
 * @param[in]  slave    = Slave number.
 * @param[out] mbx      = Mailbox to build, cleared first.
 * @param[in]  opcode   = FoE opcode.
 * @param[in]  field    = Password, packet number or error code.
 * @param[in]  data     = File name or file data, may be NULL if size is 0.
 * @param[in]  size     = Size of data, at most the mailbox size - EC_FOEOVERHEAD.
 */
static void ecx_FOEbuild(ecx_contextt *context, uint16 slave, ec_mbxbuft *mbx, uint8 opcode, uint32 field,
                         const void *data, uint16 size)
{
   ec_FOEt *FOEp = (ec_FOEt *)mbx;
   uint8 cnt;

   ec_clearmbx(mbx);
   FOEp->MbxHeader.length = htoes(0x0006 + size);
   FOEp->MbxHeader.address = htoes(0x0000);
   FOEp->MbxHeader.priority = 0x00;
   cnt = ec_nextmbxcnt(context->slavelist[slave].mbx_cnt);
   context->slavelist[slave].mbx_cnt = cnt;
   FOEp->MbxHeader.mbxtype = ECT_MBXT_FOE + (cnt << 4); /* FoE */
   FOEp->OpCode = opcode;
   FOEp->PacketNumber = htoel(field);
   /* the data is written by offset, a mailbox can be larger than ec_FOEt */
   if (size)
   {
      memcpy(&((uint8 *)mbx)[EC_FOEOVERHEAD], data, size);
   }
}

/** Write an FoE mailbox to the slave. Unlike ecx_mbxsend the slave gets longer
 * than EC_TIMEOUTTXM to empty its receive mailbox, as it may be busy for a
 * moment, and a write that is not acknowledged is repeated unchanged, with the
 * same mailbox counter. Only the answer may have been lost, and a slave that
 * did get the first write recognises the repeat and ignores it.
 *
 * @param[in]  context  = context struct
 * @param[in]  slave    = Slave number.
 * @param[in]  mbx      = Mailbox to send.
 * @return Workcounter of the write (>0 is success), 0 if the mailbox stayed full or no write was acknowledged
 */
static int ecx_FOEsend(ecx_contextt *context, uint16 slave, ec_mbxbuft *mbx)
{
   uint16 mbxl = context->slavelist[slave].mbx_l;
   int wkc = 0;
   int attempt;

   if ((mbxl == 0) || (mbxl > EC_MAXMBX))
   {
      return 0;
   }
   if (!ecx_mbxempty(context, slave, EC_FOE_TIMEOUTTXM))
   {
      return 0;
   }
   for (attempt = 0; (attempt < EC_FOE_MAXWRITE) && (wkc <= 0); attempt++)
   {
      wkc = ecx_FPWR(context->port, context->slavelist[slave].configadr, context->slavelist[slave].mbx_wo, mbxl, mbx,
                     EC_TIMEOUTRET3);
   }
   if (wkc <= 0)
   {
      /* The write may have landed with only its reply lost. A repeat is then refused by the full mailbox (WKC 0),
       * so ask the SyncManager: we waited for it to be empty above, so a full one holds our packet.
       * ecx_mbxsend in ethercatmain.c does the same check. */
      uint8 sm0stat = 0;
      if ((ecx_FPRD(context->port, context->slavelist[slave].configadr, ECT_REG_SM0STAT, sizeof(sm0stat), &sm0stat,
                    EC_TIMEOUTRET) > 0) &&
          ((sm0stat & 0x08) != 0))
      {
         wkc = 1;
      }
   }
   return wkc;
}

/** Wait for a mailbox of the slave. ecx_mbxreceive returns at once, without a
 * mailbox, if it consumed an emergency, a mailbox error or an EoE fragment.
 * That is not an answer to the transfer, so the wait goes on until the timeout.
 *
 * @param[in]  context  = context struct
 * @param[in]  slave    = Slave number.
 * @param[out] mbx      = Mailbox received.
 * @param[in]  timeout  = Timeout in us.
 * @return Workcounter (>0 is success)
 */
static int ecx_FOEreceive(ecx_contextt *context, uint16 slave, ec_mbxbuft *mbx, int timeout)
{
   osal_timert timer;
   int wkc;
   int interrupted = 0;

   osal_timer_start(&timer, timeout);
   do
   {
      ec_clearmbx(mbx);
      wkc = ecx_mbxreceive(context, slave, mbx, timeout);
   }
   while ((wkc <= 0) && (++interrupted < EC_FOE_MAXINTERRUPT) && (osal_timer_is_expired(&timer) == FALSE));

   return wkc;
}

/** The slave answered with an FoE error packet: report the code and the text.
 *
 * @param[in]  aFOEp    = Mailbox received.
 * @param[out] result   = Result of the transfer, may be NULL.
 * @return Negative error type
 */
static int ecx_FOEerror(ec_FOEt *aFOEp, ec_FOEresultt *result)
{
   uint32 code = etohl(aFOEp->ErrorCode);

   if (result)
   {
      int length = (int)etohs(aFOEp->MbxHeader.length) - 0x0006;
      int max = EC_MAXMBX - EC_FOEOVERHEAD;
      const char *text = (const char *)&((uint8 *)aFOEp)[EC_FOEOVERHEAD];
      const char *end;

      if (length > max)
      {
         length = max;
      }
      if (length > EC_FOE_MAXERRORTEXT - 1)
      {
         length = EC_FOE_MAXERRORTEXT - 1;
      }
      if (length < 0)
      {
         length = 0;
      }
      end = memchr(text, 0, length);
      if (end)
      {
         length = (int)(end - text);
      }
      result->ErrorCode = code;
      memcpy(result->ErrorText, text, length);
      result->ErrorText[length] = 0;
   }

   return (code == EC_FOE_ERR_NOTFOUND) ? -EC_ERR_TYPE_FOE_FILE_NOTFOUND : -EC_ERR_TYPE_FOE_ERROR;
}

/** FoE read, blocking.
 *
 * @param[in]  context        = context struct
 * @param[in]     slave      = Slave number.
 * @param[in]     filename   = Filename of file to read.
 * @param[in]     password   = password.
 * @param[in,out] psize      = Size in bytes of file buffer, returns bytes read from file.
 * @param[out]    p          = Pointer to file buffer
 * @param[in]     timeout    = Timeout per mailbox cycle in us, standard is EC_TIMEOUTRXM
 * @param[out]    result     = Result of the transfer: the slave's error code and text, the last packet and the
 *                             bytes received. May be NULL.
 * @return Workcounter from last slave response, or a negative error type: -EC_ERR_TYPE_FOE_ERROR (the slave sent
 *         an error packet), -EC_ERR_TYPE_FOE_FILE_NOTFOUND, -EC_ERR_TYPE_FOE_PACKETNUMBER,
 *         -EC_ERR_TYPE_FOE_BUF2SMALL or -EC_ERR_TYPE_PACKET_ERROR (an unexpected mailbox)
 */
int ecx_FOEread_ex(ecx_contextt *context, uint16 slave, char *filename, uint32 password, int *psize, void *p,
                   int timeout, ec_FOEresultt *result)
{
   ec_FOEt *aFOEp;
   int wkc;
   int32 dataread = 0;
   int32 buffersize;
   uint32 packetnumber, prevpacket = 0;
   int busy = 0;
   int maxsend, maxrecv;
   int fnsize, segmentdata;
   ec_mbxbuft MbxIn, MbxOut;
   boolean worktodo;

   buffersize = *psize;
   *psize = 0;
   ecx_FOEclearresult(result);
   ec_clearmbx(&MbxIn);
   /* Empty slave out mailbox if something is in. Timeout set to 0 */
   wkc = ecx_mbxreceive(context, slave, (ec_mbxbuft *)&MbxIn, 0);
   aFOEp = (ec_FOEt *)&MbxIn;
   maxsend = (int)context->slavelist[slave].mbx_l - EC_FOEOVERHEAD;
   maxrecv = (int)context->slavelist[slave].mbx_rl - EC_FOEOVERHEAD;
   if ((maxsend <= 0) || (maxrecv <= 0))
   {
      return 0;
   }
   fnsize = (int)strlen(filename);
   if (fnsize > maxsend)
   {
      fnsize = maxsend;
   }
   ecx_FOEbuild(context, slave, &MbxOut, ECT_FOE_READ, password, filename, (uint16)fnsize);
   /* send FoE request to slave */
   wkc = ecx_FOEsend(context, slave, (ec_mbxbuft *)&MbxOut);
   worktodo = (wkc > 0); /* succeeded to place mailbox in slave ? */
   while (worktodo)
   {
      worktodo = FALSE;
      /* read slave response */
      wkc = ecx_FOEreceive(context, slave, (ec_mbxbuft *)&MbxIn, timeout);
      if (wkc <= 0) /* failed to read slave response */
      {
         break;
      }
      /* slave response should be FoE */
      if ((aFOEp->MbxHeader.mbxtype & 0x0f) != ECT_MBXT_FOE)
      {
         /* unexpected mailbox received */
         wkc = -EC_ERR_TYPE_PACKET_ERROR;
      }
      else if (aFOEp->OpCode == ECT_FOE_DATA)
      {
         int length = (int)etohs(aFOEp->MbxHeader.length);

         /* the packet must hold the FoE header and fit in the mailbox */
         if ((length < 0x0006) || ((length - 0x0006) > maxrecv))
         {
            wkc = -EC_ERR_TYPE_PACKET_ERROR;
            break;
         }
         segmentdata = length - 0x0006;
         packetnumber = etohl(aFOEp->PacketNumber);
         if (packetnumber != (uint32)(prevpacket + 1))
         {
            wkc = -EC_ERR_TYPE_FOE_PACKETNUMBER;
            break;
         }
         if (dataread + segmentdata > buffersize)
         {
            wkc = -EC_ERR_TYPE_FOE_BUF2SMALL;
            break;
         }
         prevpacket = packetnumber;
         busy = 0;
         memcpy(p, &((uint8 *)&MbxIn)[EC_FOEOVERHEAD], segmentdata);
         dataread += segmentdata;
         p = (uint8 *)p + segmentdata;
         *psize = dataread;
         if (result)
         {
            result->PacketNumber = packetnumber;
            result->Bytes = dataread;
         }
         /* a packet shorter than a full one is the last */
         worktodo = (segmentdata == maxrecv);
         ecx_FOEbuild(context, slave, &MbxOut, ECT_FOE_ACK, packetnumber, NULL, 0);
         /* send FoE ack to slave */
         wkc = ecx_FOEsend(context, slave, (ec_mbxbuft *)&MbxOut);
         if (wkc <= 0)
         {
            worktodo = FALSE;
         }
         if (context->FOEhook)
         {
            context->FOEhook(slave, packetnumber, dataread);
         }
      }
      else if (aFOEp->OpCode == ECT_FOE_ERROR)
      {
         /* FoE error */
         wkc = ecx_FOEerror(aFOEp, result);
      }
      else if (aFOEp->OpCode == ECT_FOE_BUSY)
      {
         /* ETG.1020 18.2 Fig. 11: every Busy is answered with an Ack of the last packet number (0 before the first
          * data packet); the drive then goes on */
         if (++busy > EC_FOE_MAXBUSY)
         {
            wkc = 0; /* the caller sees a timeout */
         }
         else
         {
            osal_usleep(EC_FOE_BUSYPAUSE);
            ecx_FOEbuild(context, slave, &MbxOut, ECT_FOE_ACK, prevpacket, NULL, 0);
            wkc = ecx_FOEsend(context, slave, (ec_mbxbuft *)&MbxOut);
            worktodo = (wkc > 0);
         }
      }
      else
      {
         /* unexpected mailbox received */
         wkc = -EC_ERR_TYPE_PACKET_ERROR;
      }
   }

   return wkc;
}

/** FoE read, blocking.
 *
 * @param[in]  context        = context struct
 * @param[in]     slave      = Slave number.
 * @param[in]     filename   = Filename of file to read.
 * @param[in]     password   = password.
 * @param[in,out] psize      = Size in bytes of file buffer, returns bytes read from file.
 * @param[out]    p          = Pointer to file buffer
 * @param[in]     timeout    = Timeout per mailbox cycle in us, standard is EC_TIMEOUTRXM
 * @return Workcounter from last slave response, or a negative error type, see ecx_FOEread_ex
 */
int ecx_FOEread(ecx_contextt *context, uint16 slave, char *filename, uint32 password, int *psize, void *p, int timeout)
{
   return ecx_FOEread_ex(context, slave, filename, password, psize, p, timeout, NULL);
}

/** FoE write, blocking.
 *
 * @param[in]  context        = context struct
 * @param[in]  slave      = Slave number.
 * @param[in]  filename   = Filename of file to write.
 * @param[in]  password   = password.
 * @param[in]  psize      = Size in bytes of file buffer.
 * @param[out] p          = Pointer to file buffer
 * @param[in]  timeout    = Timeout per mailbox cycle in us, standard is EC_TIMEOUTRXM
 * @param[out] result     = Result of the transfer: the slave's error code and text, the last packet the slave
 *                          acknowledged and the bytes it acknowledged. May be NULL.
 * @return Workcounter from last slave response, or a negative error type: -EC_ERR_TYPE_FOE_ERROR (the slave sent
 *         an error packet), -EC_ERR_TYPE_FOE_FILE_NOTFOUND, -EC_ERR_TYPE_FOE_PACKETNUMBER or
 *         -EC_ERR_TYPE_PACKET_ERROR (an unexpected mailbox)
 */
int ecx_FOEwrite_ex(ecx_contextt *context, uint16 slave, char *filename, uint32 password, int psize, void *p,
                    int timeout, ec_FOEresultt *result)
{
   ec_FOEt *aFOEp;
   int wkc;
   uint32 packetnumber, sendpacket = 0;
   int maxsend;
   int fnsize;
   int sent = 0;        /* bytes in the packets sent so far */
   int segmentdata = 0; /* size of the last packet sent */
   int busy = 0;
   boolean lastpacket = FALSE;
   ec_mbxbuft MbxIn, MbxOut;
   boolean worktodo;

   ecx_FOEclearresult(result);
   ec_clearmbx(&MbxIn);
   /* Empty slave out mailbox if something is in. Timeout set to 0 */
   wkc = ecx_mbxreceive(context, slave, (ec_mbxbuft *)&MbxIn, 0);
   aFOEp = (ec_FOEt *)&MbxIn;
   maxsend = (int)context->slavelist[slave].mbx_l - EC_FOEOVERHEAD;
   if (maxsend <= 0)
   {
      return 0;
   }
   fnsize = (int)strlen(filename);
   if (fnsize > maxsend)
   {
      fnsize = maxsend;
   }
   ecx_FOEbuild(context, slave, &MbxOut, ECT_FOE_WRITE, password, filename, (uint16)fnsize);
   /* send FoE request to slave */
   wkc = ecx_FOEsend(context, slave, (ec_mbxbuft *)&MbxOut);
   worktodo = (wkc > 0); /* succeeded to place mailbox in slave ? */
   while (worktodo)
   {
      worktodo = FALSE;
      /* read slave response */
      wkc = ecx_FOEreceive(context, slave, (ec_mbxbuft *)&MbxIn, timeout);
      if (wkc <= 0) /* failed to read slave response */
      {
         break;
      }
      /* slave response should be FoE */
      if ((aFOEp->MbxHeader.mbxtype & 0x0f) != ECT_MBXT_FOE)
      {
         /* unexpected mailbox received */
         wkc = -EC_ERR_TYPE_PACKET_ERROR;
         break;
      }
      switch (aFOEp->OpCode)
      {
         case ECT_FOE_ACK:
         {
            packetnumber = etohl(aFOEp->PacketNumber);
            if (packetnumber != sendpacket)
            {
               /* FoE error */
               wkc = -EC_ERR_TYPE_FOE_PACKETNUMBER;
               break;
            }
            busy = 0;
            if (result)
            {
               result->PacketNumber = sendpacket;
               result->Bytes = sent;
            }
            if (context->FOEhook)
            {
               context->FOEhook(slave, packetnumber, psize - sent);
            }
            if (lastpacket)
            {
               /* the last packet is acknowledged */
               break;
            }
            /* EOF is defined as packetsize < full packetsize, so a file that is empty or ends on a full
             * packet gets a final packet with less (or no) data */
            segmentdata = psize - sent;
            if (segmentdata > maxsend)
            {
               segmentdata = maxsend;
            }
            lastpacket = (segmentdata < maxsend);
            ecx_FOEbuild(context, slave, &MbxOut, ECT_FOE_DATA, sendpacket + 1, (uint8 *)p + sent,
                         (uint16)segmentdata);
            sendpacket++;
            sent += segmentdata;
            /* send FoE data to slave */
            wkc = ecx_FOEsend(context, slave, (ec_mbxbuft *)&MbxOut);
            worktodo = (wkc > 0);
            break;
         }
         case ECT_FOE_BUSY:
         {
            if (++busy > EC_FOE_MAXBUSY)
            {
               wkc = 0;
               break;
            }
            osal_usleep(EC_FOE_BUSYPAUSE);
            if (sendpacket == 0)
            {
               /* the request is not answered yet, there is nothing to send again */
               worktodo = TRUE;
               break;
            }
            /* send the data packet again */
            ecx_FOEbuild(context, slave, &MbxOut, ECT_FOE_DATA, sendpacket, (uint8 *)p + (sent - segmentdata),
                         (uint16)segmentdata);
            wkc = ecx_FOEsend(context, slave, (ec_mbxbuft *)&MbxOut);
            worktodo = (wkc > 0);
            break;
         }
         case ECT_FOE_ERROR:
         {
            /* FoE error */
            wkc = ecx_FOEerror(aFOEp, result);
            break;
         }
         default:
         {
            /* unexpected mailbox received */
            wkc = -EC_ERR_TYPE_PACKET_ERROR;
            break;
         }
      }
   }

   return wkc;
}

/** FoE write, blocking.
 *
 * @param[in]  context        = context struct
 * @param[in]  slave      = Slave number.
 * @param[in]  filename   = Filename of file to write.
 * @param[in]  password   = password.
 * @param[in]  psize      = Size in bytes of file buffer.
 * @param[out] p          = Pointer to file buffer
 * @param[in]  timeout    = Timeout per mailbox cycle in us, standard is EC_TIMEOUTRXM
 * @return Workcounter from last slave response, or a negative error type, see ecx_FOEwrite_ex
 */
int ecx_FOEwrite(ecx_contextt *context, uint16 slave, char *filename, uint32 password, int psize, void *p, int timeout)
{
   return ecx_FOEwrite_ex(context, slave, filename, password, psize, p, timeout, NULL);
}

#ifdef EC_VER1
int ec_FOEdefinehook(void *hook)
{
   return ecx_FOEdefinehook(&ecx_context, hook);
}

int ec_FOEread(uint16 slave, char *filename, uint32 password, int *psize, void *p, int timeout)
{
   return ecx_FOEread(&ecx_context, slave, filename, password, psize, p, timeout);
}

int ec_FOEwrite(uint16 slave, char *filename, uint32 password, int psize, void *p, int timeout)
{
   return ecx_FOEwrite(&ecx_context, slave, filename, password, psize, p, timeout);
}
#endif
