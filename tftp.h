#ifndef __TFTP_H__
#define __TFTP_H__

#include <taskLib.h> 
#include <libfile/file_sys.h>
#include <libsys/verctl.h>
#include <ip/socket.h>    
#include <ip/in.h>        
#include <ip/inet.h>      
#include <ip/errno.h> 
#include <stdlib.h>       
#include <stdio.h>        
#include <string.h>        
#include <errnoLib.h>  
#include <types.h>  
#include <sys/stat.h>
#include <arpa/inet.h>
#include <stddef.h> 

#define bool 	int
#define false 	0
#define true 	1

/*TFTP Protocol Constants */
#define DEFAULT_PORT 		69
#define DEFAULT_TIMEOUT 	3
#define DEFAULT_RETRY 		3
#define DEFAULT_BLKSIZE 	512
#define MAX_TIMEOUT 		255
#define MIN_TIMEOUT 		1
#define MAX_BLKSIZE 		5120
#define MIN_BLKSIZE 		8

#define MAX_FILENAME 		256
#define MAX_MODE_LEN 		16
#define MAX_OPTIONS 		8
#define MAX_OPTION_LEN 		64
#define MAX_DATA_LEN 		65464
#define MAX_ERRMSG_LEN 		128
#define MAX_SESSIONS 		10
#define MAX_REQSIZE 		1500
#define MAX_ACKSIZE 		8
#define OPCODE_SIZE 		2
#define BLOCK_NUM_SIZE 		2
#define ERRCODE_SIZE 		2

#define ACK_PKT_SIZE 			4
#define MAX_CONCURRENT_READS 	3

/*ERROR CODES*/
#define TFTP_ERR_UNDEFINED 			0
#define TFTP_ERR_FILE_NOT_FOUND 	1
#define TFTP_ERR_ACCESS_VIOL 		2
#define TFTP_ERR_DISK_FULL 			3
#define TFTP_ERR_ILLEGAL_OP 		4
#define TFTP_ERR_UNKNOWN_TID 		5
#define TFTP_ERR_FILE_EXISTS 		6
#define TFTP_ERR_NO_SUCH_USER 		7

/*TFTP Opcodes*/
typedef enum
{
    OPCODE_NONE = 	0,
    OPCODE_RRQ = 	1,
    OPCODE_WRQ = 	2,
    OPCODE_DATA = 	3,
    OPCODE_ACK = 	4,
    OPCODE_ERR = 	5,
    OPCODE_OACK = 	6
} tftp_opcode_t;


/*TFTP Configuration*/
typedef struct
{
    bool enabled;
    uint16_t port;
    uint8_t timeout_s;
    uint8_t retries;
} tftp_config_t;

/*TFTP Option Field*/
typedef struct __attribute__((packed))
{
    char name[MAX_OPTION_LEN];
    char value[MAX_OPTION_LEN];
} tftp_option_t;

/*TFTP Packet's data container when receiveing*/
typedef struct __attribute__((packed))
{
    uint16_t opcode;
    char filename[MAX_FILENAME];
    char mode[MAX_MODE_LEN];
    tftp_option_t options[MAX_OPTIONS];
    uint8_t opt_count;
} tftp_req_pkt_t;

typedef struct __attribute__((packed))
{
    uint16_t opcode;
    uint16_t block;
    uint8_t data[MAX_DATA_LEN];
    uint16_t len;
} tftp_data_pkt_t;

typedef struct __attribute__((packed))
{
    uint16_t opcode;
    uint16_t block;
} tftp_ack_pkt_t;

typedef struct __attribute__((packed))
{
    uint16_t opcode;
    uint16_t code;
    char msg[MAX_ERRMSG_LEN];
} tftp_err_pkt_t;

typedef struct __attribute__((packed))
{
    uint16_t opcode;
    tftp_option_t options[MAX_OPTIONS];
    uint8_t opt_count;
} tftp_oack_pkt_t;

/*Global variables & Semaphores*/
extern tftp_config_t global_config;
extern SEM_ID config_sem, session_table_sem, concurrency_sem, port_sem;
extern TASK_ID listenerTaskID;
extern int req_socketID;
extern struct sockaddr_in req_socket;
extern int active_reads, active_writes;

/*Session Structure*/
typedef enum
{
    OP_READ,
    OP_WRITE
} op_t;

typedef enum
{
    STATE_INIT = 0,
    STATE_OACK_SENT,
    STATE_TRANSFER,
    STATE_DONE,
    STATE_ERROR
} session_state_t;

typedef struct session
{
	uint8_t session_index;
	
    /* --- Task / Socket Context --- */
    TASK_ID id;
    int sockfd;
    uint16_t server_port;
    struct sockaddr_in client_addr;
    struct sockaddr_in original_client;
    op_t op;
    char filename[MAX_FILENAME];

    /* --- Negotiated Options (RFC 2347–2349) --- */
    uint16_t blksize;
    uint8_t timeout_s;
    uint32_t tsize;
    bool opt_blksize;
    bool opt_timeout;
    bool opt_tsize;
    bool oack_needed;

    /* --- File and Data Management --- */
    FCB_POINT *fp;
    uint16_t cur_block;
    uint8_t retries_left;
    uint32_t bytes_transferred;

    /* --- Transfer State --- */
    session_state_t state;
    tftp_config_t cfg;

    /* --- Options Echo for OACK --- */
    tftp_option_t options[MAX_OPTIONS];
    uint8_t opt_count;
    
} session_t;

typedef struct session_metadata 
{
    uint8_t session_index;
    tftp_req_pkt_t req_pkt;
    struct sockaddr_in client_addr;
    op_t op;
    TASK_ID id; 
    int server_port;
    char filename[MAX_FILENAME];
    tftp_option_t options[MAX_OPTIONS];
} session_metadata_t;

session_metadata_t *session_table[MAX_SESSIONS];

/* Packet Parsing Functions */
bool tftp_parse_request_packet(uint8_t *buf, int len, tftp_opcode_t *opcode, void *pkt);
bool parse_oack_options(char *ptr, char *end, tftp_oack_pkt_t *p);
bool parse_filename_mode_options(char *ptr, char *end, tftp_req_pkt_t *p);

void tftp_handle_request(tftp_req_pkt_t *pkt, struct sockaddr_in *client);

/* WRQ related functions */
void tftp_wrq_worker(int session_index);
bool tftp_send_ack(session_t *sess, uint16_t block_num);
bool wait_for_first_data(session_t *sess);
bool wait_for_data(session_t *sess, tftp_data_pkt_t *data_pkt, 
                   struct sockaddr_in *src_addr, uint16_t expected_block, uint8_t *recv_buf);
bool handle_oack_negotiation(session_t *sess, int *retries_left);
bool handle_standard_negotiation(session_t *sess, int *retries_left);

/* RRQ related functions */
void tftp_rrq_worker(int session_index);
bool send_first_data_packet(session_t *sess);
bool send_oack(session_t *sess);
bool wait_for_ack(session_t *sess, uint16_t expected_block);
bool handle_rrq_oack_negotiation(session_t *sess, int *retries_left);

/* Session management functions */
session_t *allocate_session(tftp_req_pkt_t *pkt, struct sockaddr_in *client);
session_t *acquire_session(int session_index);
void release_session(session_t *sess);
void free_session(session_t *sess);
bool create_session_socket(session_t *sess);
UINT32 calculate_filesize(session_t *sess);

/* Utility functions */
void tftp_send_error(int sockID, const struct sockaddr_in *client, uint16_t code, const char *msg);
bool find_existing_session(struct sockaddr_in *client, tftp_req_pkt_t *pkt);
bool tftp_check_concurrency(op_t op);
session_metadata_t *create_session_metadata(tftp_req_pkt_t *pkt, struct sockaddr_in *client);
bool start_session_task(session_metadata_t *meta);

/* Listener and socket functions */
void listener_task(void);
bool create_req_socket(void);
size_t strnlen(const char *s, size_t maxlen);
bool is_network_interface_available(int sockfd);
bool recreate_socket(session_t *sess);

#endif /* __TFTP_H__ */

