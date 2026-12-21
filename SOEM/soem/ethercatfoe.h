/* Modified by Duatic AG, 2026-12-10: FoE result type and _ex functions (see
 * ethercatfoe.c). Licensed under the same terms as SOEM (GPL-2.0 with eCos
 * exception). */

/*
 * Licensed under the GNU General Public License version 2 with exceptions. See
 * LICENSE file in the project root for full license information
 */

/** \file
 * \brief
 * Headerfile for ethercatfoe.c
 */

#ifndef _ethercatfoe_
#define _ethercatfoe_

#ifdef __cplusplus
extern "C"
{
#endif

/** Size of the text of an FoE error packet that ec_FOEresultt holds, with the terminating zero */
#define EC_FOE_MAXERRORTEXT 128

/** Result of an FoE transfer, see ecx_FOEread_ex and ecx_FOEwrite_ex. */
typedef struct
{
   /** Error code of the slave's FoE error packet, 0 if there was none */
   uint32 ErrorCode;
   /** Text of the slave's FoE error packet, zero terminated */
   char ErrorText[EC_FOE_MAXERRORTEXT];
   /** Number of the last packet the slave acknowledged (write) or that was received (read), 0 if none */
   uint32 PacketNumber;
   /** Bytes the slave acknowledged (write) or that were received (read) */
   int32 Bytes;
} ec_FOEresultt;

#ifdef EC_VER1
int ec_FOEdefinehook(void *hook);
int ec_FOEread(uint16 slave, char *filename, uint32 password, int *psize, void *p, int timeout);
int ec_FOEwrite(uint16 slave, char *filename, uint32 password, int psize, void *p, int timeout);
#endif

int ecx_FOEdefinehook(ecx_contextt *context, void *hook);
int ecx_FOEread(ecx_contextt *context, uint16 slave, char *filename, uint32 password, int *psize, void *p, int timeout);
int ecx_FOEwrite(ecx_contextt *context, uint16 slave, char *filename, uint32 password, int psize, void *p, int timeout);
int ecx_FOEread_ex(ecx_contextt *context, uint16 slave, char *filename, uint32 password, int *psize, void *p, int timeout, ec_FOEresultt *result);
int ecx_FOEwrite_ex(ecx_contextt *context, uint16 slave, char *filename, uint32 password, int psize, void *p, int timeout, ec_FOEresultt *result);

#ifdef __cplusplus
}
#endif

#endif
