#include "tftp.h"

void listener_task(void)
{
    char buffer[MAX_REQSIZE];
    int len = -1;

    if(!create_req_socket())
	{
		syslog(LOG_ERR ,"Fail to create The listener request socket\n");
	}

    while (1)
    {
        struct sockaddr_in client;
        int clilen = sizeof(client);
        int sockID = -1;
        tftp_opcode_t opcode;
        tftp_req_pkt_t req_pkt;
        
        semTake(config_sem, WAIT_FOREVER);
        tftp_config_t cfg = global_config;
        semGive(config_sem);

        if (!cfg.enabled)
        {
            taskDelay(1);
            continue;
        }
        
        semTake(port_sem, WAIT_FOREVER);
        sockID = req_socketID;
        semGive(port_sem);
        
        if(!is_network_interface_available(sockID))
    	{
    		syslog(LOG_ERR ,"The listener request socket is down\n");
			if(!create_req_socket())
			{
				syslog(LOG_ERR ,"Fail to recreate The listener request socket\n");
				continue;
			}
		}
        
		memset(buffer, 0, sizeof(buffer)); 
		   
        len = recvfrom(sockID, buffer, sizeof(buffer), 0,
                          (struct sockaddr *)&client, &clilen);
        if (len < 4)
        {
            continue;
        }

        memset(&req_pkt, 0, sizeof(req_pkt));
        
        if (!tftp_parse_request_packet((uint8_t *)buffer, len, &opcode, &req_pkt))
        {
            syslog(LOG_ERR ,"Invalid or unsupported TFTP packet received\n");
            continue;
        }
        
        if (opcode != OPCODE_RRQ && opcode != OPCODE_WRQ)
        {
            syslog(LOG_ERR ,"Invalid or unsupported TFTP request received\n");
            continue;
        }
        
        tftp_handle_request(&req_pkt, &client);
    }
    
    semTake(port_sem, WAIT_FOREVER);
    close(req_socketID);
    semGive(port_sem);
}

size_t strnlen(const char *s, size_t maxlen)
{
    size_t len = 0;
    while (len < maxlen && s[len] != '\0')
        len++;
    return len;
}

bool create_req_socket(void)
{
    struct sockaddr_in servaddr;
    int sockID = -1;

    if ((sockID = socket(AF_INET, SOCK_DGRAM, 0)) < 0)
    {
        syslog(LOG_ERR ,"Failed to create socket! errno=0x%x\n", errnoGet());
        return false;
    }

    memset(&servaddr, 0, sizeof(servaddr));
    servaddr.sin_len = sizeof(struct sockaddr_in);
    servaddr.sin_family = AF_INET;
    servaddr.sin_addr.s_addr = INADDR_ANY;
    
    semTake(config_sem, WAIT_FOREVER);
    servaddr.sin_port = htons(global_config.port);
    semGive(config_sem);

    if (bind(sockID, (struct sockaddr *)&servaddr, sizeof(servaddr)) < 0)
    {
        syslog(LOG_ERR ,"Failed to bind socket! errno=0x%x\n", errnoGet());
        close(sockID);
        sockID = -1;
        return false;
    }
    
    semTake(port_sem, WAIT_FOREVER);
    req_socketID = sockID;
    semGive(port_sem);
    
    return true;
}

bool tftp_parse_request_packet(uint8_t *buf, int len, tftp_opcode_t *opcode, void *pkt)
{
    bool is_success = false;
    int skip = 0;
    
    if (!buf || !pkt || !opcode || len < OPCODE_SIZE)
        return false;

    *opcode = ntohs(*(uint16_t *)buf);
    
    switch (*opcode)
    {
        case OPCODE_RRQ:
        case OPCODE_WRQ:
        {
            tftp_req_pkt_t *p = (tftp_req_pkt_t *)pkt;
            memset(p, 0, sizeof(*p));
            p->opcode = *opcode;

            char *ptr = (char *)(buf + OPCODE_SIZE);
            char *end = (char *)(buf + len);

            is_success = parse_filename_mode_options(ptr, end, p);
            break;
        }

        case OPCODE_DATA:
        {
            if (len < OPCODE_SIZE + BLOCK_NUM_SIZE)
                return false;
            
            skip = OPCODE_SIZE + BLOCK_NUM_SIZE;
            tftp_data_pkt_t *p = (tftp_data_pkt_t *)pkt;
            memset(p, 0, sizeof(*p));
            
            p->opcode = *opcode;
            p->block = ntohs(*(uint16_t *)(buf + OPCODE_SIZE));
            
            p->len = len - skip;
            if (p->len > MAX_DATA_LEN)
                p->len = MAX_DATA_LEN;
            memcpy(p->data, buf + skip, p->len);
            
            is_success = true;
            break;
        }

        case OPCODE_ACK:
        {
            if (len != OPCODE_SIZE + BLOCK_NUM_SIZE)
                return false;
                
            tftp_ack_pkt_t *p = (tftp_ack_pkt_t *)pkt;
            memset(p, 0, sizeof(*p));
            
            p->opcode = *opcode;
            p->block = ntohs(*(uint16_t *)(buf + OPCODE_SIZE));
            
            is_success = true;
            break;
        }

        case OPCODE_ERR:
        {
            skip = OPCODE_SIZE + ERRCODE_SIZE;
            if (len < skip)
                return false;
            
            tftp_err_pkt_t *p = (tftp_err_pkt_t *)pkt;
            memset(p, 0, sizeof(*p));
            
            p->opcode = *opcode;
            p->code = ntohs(*(uint16_t *)(buf + OPCODE_SIZE));
            
            size_t msg_len = strnlen((char *)(buf + skip), len - skip);
            if (msg_len >= MAX_ERRMSG_LEN)
                msg_len = MAX_ERRMSG_LEN - 1;
            strncpy(p->msg, (char *)(buf + skip), msg_len);
            p->msg[msg_len] = '\0';
            
            is_success = true;
            break;
        }

        case OPCODE_OACK:
        {
            if (len < OPCODE_SIZE)
                return false;
                
            tftp_oack_pkt_t *p = (tftp_oack_pkt_t *)pkt;
            memset(p, 0, sizeof(*p));
            p->opcode = *opcode;

            char *ptr = (char *)(buf + OPCODE_SIZE);
            char *end = (char *)(buf + len);
            
            is_success = parse_oack_options(ptr, end, p);
            break;
        }

        default:
            is_success = false;
    }

    return is_success;
}

bool parse_oack_options(char *ptr, char *end, tftp_oack_pkt_t *pkt)
{
    char *opt_name, *opt_value;
    size_t opt_name_len, opt_value_len;
    
    pkt->opt_count = 0;

    while (ptr < end && pkt->opt_count < MAX_OPTIONS)
    {
        opt_name = ptr;
        opt_name_len = strnlen(opt_name, (size_t)(end - ptr));
        if (opt_name_len == 0)
            break;

        strncpy(pkt->options[pkt->opt_count].name, opt_name, MAX_OPTION_LEN - 1);
        pkt->options[pkt->opt_count].name[MAX_OPTION_LEN - 1] = '\0';
        ptr += opt_name_len + 1;
        if (ptr >= end)
            break;

        opt_value = ptr;
        opt_value_len = strnlen(opt_value, (size_t)(end - ptr));
        if (opt_value_len == 0)
            break;

        strncpy(pkt->options[pkt->opt_count].value, opt_value, MAX_OPTION_LEN - 1);
        pkt->options[pkt->opt_count].value[MAX_OPTION_LEN - 1] = '\0';
        ptr += opt_value_len + 1;

        pkt->opt_count++;
    }

    return true;
}

bool parse_filename_mode_options(char *ptr, char *end, tftp_req_pkt_t *pkt)
{
    char *opt_name, *opt_value;
    size_t opt_name_len, opt_value_len, fname_len, mode_len;
    
    /* Filename */
    fname_len = strnlen(ptr, (size_t)(end - ptr));
    if (fname_len == 0 || fname_len >= MAX_FILENAME)
        return false;
    
    size_t i;
    bool isSpecial = false;
	for (i = 0; i < fname_len && i < MAX_FILENAME - 1; i++) 
	{
	    char c = ptr[i];
	    if (isalnum((unsigned char)c) || c == '.' || c == '-' || c == '_') 
		{
	        pkt->filename[i] = c;
	    } 
		else 
		{
			isSpecial = true;
	        pkt->filename[i] = '_';  
	    }
	}
	
	if(isSpecial)
	{
		syslog(LOG_ERR ,"[Parsing req] Request filename with special char converted to: %s\n", pkt->filename);
	}

    pkt->filename[MAX_FILENAME - 1] = '\0';
    ptr += fname_len + 1;
    if (ptr >= end)
        return false; 

    /* Mode */
    mode_len = strnlen(ptr, (size_t)(end - ptr));
    if (mode_len == 0 || mode_len >= MAX_MODE_LEN)
        return false;

    strncpy(pkt->mode, ptr, MAX_MODE_LEN - 1);
    pkt->mode[MAX_MODE_LEN - 1] = '\0';
    ptr += mode_len + 1;

    /* Options */
    pkt->opt_count = 0;
    while (ptr < end && pkt->opt_count < MAX_OPTIONS)
    {
        opt_name = ptr;
        opt_name_len = strnlen(opt_name, (size_t)(end - ptr));
        if (opt_name_len == 0)
            break;

        strncpy(pkt->options[pkt->opt_count].name, opt_name, MAX_OPTION_LEN - 1);
        pkt->options[pkt->opt_count].name[MAX_OPTION_LEN - 1] = '\0';
        ptr += opt_name_len + 1;
        if (ptr >= end)
            break;

        opt_value = ptr;
        opt_value_len = strnlen(opt_value, (size_t)(end - ptr));
        if (opt_value_len == 0)
            break;

        strncpy(pkt->options[pkt->opt_count].value, opt_value, MAX_OPTION_LEN - 1);
        pkt->options[pkt->opt_count].value[MAX_OPTION_LEN - 1] = '\0';
        ptr += opt_value_len + 1;
                
        pkt->opt_count++;
    }

    return true;
}

void tftp_handle_request(tftp_req_pkt_t *pkt, struct sockaddr_in *client)
{
    session_metadata_t  *meta;
    bool existing = false;
    op_t op_type;
    int sockID;
    
    if (!pkt || !client)
        return;
    
    existing = find_existing_session(client, pkt);
    if (existing)
    {
        syslog(LOG_ERR ,"[handle req] Request is duplicate so ignored\n");
        return;
    }

    op_type = (pkt->opcode == OPCODE_RRQ) ? OP_READ : OP_WRITE;
    if (!tftp_check_concurrency(op_type))
    {
    	syslog(LOG_ERR ,"[handle req] Server busy: too many concurrent transfers\n");
        return;
    }
    
    meta = create_session_metadata(pkt, client);
    if (!meta)
    {
    	syslog(LOG_ERR ,"[handle req] cannot allocate session metadata\n");
        return;
    }
    
    switch (pkt->opcode)
    {
        case OPCODE_RRQ:
        case OPCODE_WRQ:
            if (!start_session_task(meta)) 
            {
                semTake(session_table_sem, WAIT_FOREVER);
                free(session_table[meta->session_index]);
                session_table[meta->session_index] = NULL;
                semGive(session_table_sem);
                return;
            }
            break;

        default:
        	syslog(LOG_ERR ,"[handle req] Unsupported TFTP operation\n");
            free(meta);
            break;
    }
}

bool handle_oack_negotiation(session_t *sess, int *retries_left) 
{
    while (*retries_left > 0) 
    {
        (*retries_left)--;
        
        if (!send_oack(sess)) 
        {
            syslog(LOG_ERR ,"[WRQ] Failed to send OACK (retries left: %d)\n", *retries_left);
            continue;
        }
              
        if (wait_for_first_data(sess)) 
        {
            return true;
        } 
    }
    return false;
}

bool handle_standard_negotiation(session_t *sess, int *retries_left) 
{
    while (*retries_left > 0) 
    {
        (*retries_left)--;
        
        if (!tftp_send_ack(sess, 0)) 
        {
           syslog(LOG_ERR ,"[WRQ] Failed to send ACK(0)\n");
           continue;
        }
        
        if (wait_for_first_data(sess)) 
        {
            return true;
        } 
    }
    return false;
}

void tftp_wrq_worker(int session_index)
{    
    if (session_index < 0 || session_index >= MAX_SESSIONS) 
    {
        syslog(LOG_ERR ,"[WRQ] ERROR: Invalid session index: %d\n", session_index);
        return;
    }

    session_t *sess = acquire_session(session_index);
    if (!sess) 
    {
        syslog(LOG_ERR ,"[WRQ] ERROR: Failed to acquire session %d\n", session_index);
        return;
    }

    bool data_received = false;
    bool transfer_complete = false;
    int retries_left = sess->cfg.retries;
    
    uint8_t *recv_buf = NULL;
    tftp_data_pkt_t *data_pkt = NULL;
    
    recv_buf = (uint8_t *)malloc(sess->blksize + OPCODE_SIZE + BLOCK_NUM_SIZE);
    data_pkt = (tftp_data_pkt_t *)malloc(sizeof(tftp_data_pkt_t));
    
    if (!recv_buf || !data_pkt) 
    {
        syslog(LOG_ERR ,"[WRQ] ERROR: Initial memory allocation failed\n");
        if (recv_buf) free(recv_buf);
        if (data_pkt) free(data_pkt);
        release_session(sess);
        return;
    }

    if (sess->sockfd < 0) 
    {
        syslog(LOG_ERR ,"[WRQ] ERROR: Invalid socket %d\n", sess->sockfd);
        free(recv_buf);
        free(data_pkt);
        release_session(sess);
        return;
    }

    sess->fp = file_open(sess->filename, "w", NULL);
    if (!sess->fp) 
    {
        syslog(LOG_ERR ,"[WRQ] ERROR: Cannot create file %s\n", sess->filename);
        tftp_send_error(sess->sockfd, &sess->original_client, TFTP_ERR_ACCESS_VIOL, "Cannot access file");
        free(recv_buf);
        free(data_pkt);
        sess->state = STATE_ERROR;
        release_session(sess);
        return;
    }

    if (sess->opt_blksize || sess->opt_timeout || sess->opt_tsize) 
    {
        data_received = handle_oack_negotiation(sess, &retries_left);
    } 
    else
    {
        data_received = handle_standard_negotiation(sess, &retries_left);
    }
     
    transfer_complete = (sess->cur_block == 1 && sess->bytes_transferred < sess->blksize);
    if (!data_received) 
    {        
        if (sess->fp) 
        {
            file_close(sess->fp);
            sess->fp = NULL;
        }
        free(recv_buf);
        free(data_pkt);
        sess->state = STATE_ERROR;
        tftp_send_error(sess->sockfd, &sess->original_client, TFTP_ERR_UNDEFINED, "Session establishment failed");
        release_session(sess);
        return;
    }

    if (transfer_complete) 
    {
        size_t total_bytes = sess->bytes_transferred;
        if (sess->fp) 
        {
            file_close(sess->fp);
            sess->fp = NULL;
        }
        free(recv_buf);
        free(data_pkt);
        sess->state = STATE_DONE;
        release_session(sess);
        return;
    }
        
    sess->state = STATE_TRANSFER;
    sess->retries_left = sess->cfg.retries;
    retries_left = sess->retries_left;

    bool transfer_active = true;
    
    while (transfer_active && retries_left > 0) 
    {
        session_state_t state = sess->state;
        uint16_t cur_block = sess->cur_block;
        
        if (state != STATE_TRANSFER) 
        {
            syslog(LOG_ERR ,"[WRQ] Session state changed to %d, exiting transfer loop\n", state);
            break;
        }
        
        memset(data_pkt, 0, sizeof(tftp_data_pkt_t));
        
        struct sockaddr_in src_addr;
        uint16_t expected_block = cur_block + 1;
        
        if (wait_for_data(sess, data_pkt, &src_addr, expected_block, recv_buf))
        {
            sess->retries_left = sess->cfg.retries;
            retries_left = sess->retries_left;

            if (data_pkt->len > 0) 
            {
                if (!sess->fp) 
                {
                    syslog(LOG_ERR ,"[WRQ] ERROR: File pointer is NULL\n");
                    break;
                }
                
                UINT32 written = file_write(sess->fp, data_pkt->data, data_pkt->len);
                if (written != data_pkt->len) 
                {
                    syslog(LOG_ERR ,"[WRQ] File write error at block %d: wrote %d of %d bytes\n", 
                          data_pkt->block, written, data_pkt->len);
                    tftp_send_error(sess->sockfd, &src_addr, TFTP_ERR_DISK_FULL, "Disk full or write error");
                    if (sess->fp) 
				    {
				        file_close(sess->fp);
				        sess->fp = NULL;
				        file_erase(sess->filename, NULL);
				    }
                    break;
                }
                
                sess->bytes_transferred += data_pkt->len;
            }
            else
            {
            	continue;
			}
            
            if (!tftp_send_ack(sess, data_pkt->block)) 
            {
                syslog(LOG_ERR ,"[WRQ] Failed to send ACK(%d)\n", data_pkt->block);
                break;
            } 

            sess->cur_block = data_pkt->block;
            cur_block = sess->cur_block;
            
            if (data_pkt->len < sess->blksize || sess->bytes_transferred == sess->tsize)
			{
				transfer_active = false;
				break;
			} 
        } 
        else 
        {
            sess->retries_left--;
            retries_left = sess->retries_left;
            cur_block = sess->cur_block;
            
            if (retries_left == 0) 
            {
                syslog(LOG_ERR ,"[WRQ] Transfer aborted: no DATA after retries\n");
                transfer_active = false;
            } 
            else if (cur_block > 0) 
            {
                tftp_send_ack(sess, cur_block);
            }
        } 
    }

    size_t final_bytes = sess->bytes_transferred;
    sess->state = STATE_DONE;
    
    syslog(LOG_NOTICE ,"[WRQ] Transfer complete for %s (%lu bytes)\n", 
          sess->filename, (unsigned long)final_bytes);

    free(recv_buf);
    free(data_pkt);
    
    release_session(sess);
}

bool tftp_send_ack(session_t *sess, uint16_t block_num)
{
    if (!sess)
        return false;
        
    uint16_t opcode, block; 
    uint8_t ack_buf[4];

    if (sess->sockfd < 0) 
    {
        return false;
    }
    
    if(!is_network_interface_available(sess->sockfd))
	{
		syslog(LOG_ERR ,"The session socket is down\n");
		if(!recreate_socket(sess))
		{
			syslog(LOG_ERR ,"Fail to recreate The listener request socket\n");
			return false;
		}
	}

    opcode = htons(OPCODE_ACK);
    block = htons(block_num);
    
    memcpy(ack_buf, &opcode, OPCODE_SIZE);
    memcpy(ack_buf + OPCODE_SIZE, &block, BLOCK_NUM_SIZE);

    ssize_t sent = sendto(sess->sockfd, ack_buf, OPCODE_SIZE + BLOCK_NUM_SIZE, 0, 
                            (struct sockaddr *)&sess->client_addr, sizeof(sess->client_addr));
    
    if (sent < 0) 
    {
        syslog(LOG_ERR ,"[WRQ] Failed to send ACK(%d) from port %d, errno=0x%x\n", 
              block_num, sess->server_port, errnoGet());
        return false;
    }
    
    return true;
}

bool wait_for_first_data(session_t *sess)
{
    if (!sess)
        return false;
        
    struct sockaddr_in src_addr;
    uint16_t cur_block;
    
    uint8_t *recv_buf = (uint8_t *)malloc(sess->blksize + OPCODE_SIZE + BLOCK_NUM_SIZE);
    tftp_data_pkt_t *data_pkt = (tftp_data_pkt_t *)malloc(sizeof(tftp_data_pkt_t));
    
    if (!recv_buf || !data_pkt) 
    {
        syslog(LOG_ERR ,"[WRQ] ERROR: Failed to allocate data packet\n");
        if (recv_buf) free(recv_buf);
        if (data_pkt) free(data_pkt);
        return false;
    }
    memset(data_pkt, 0, sizeof(tftp_data_pkt_t));
        
    cur_block = sess->cur_block;
        
    if (wait_for_data(sess, data_pkt, &src_addr, 1, recv_buf)) 
    {
        if (!sess->fp) 
        {
            syslog(LOG_ERR ,"[WRQ] ERROR: File pointer null during first data\n");
            free(recv_buf);
            free(data_pkt);
            return false;
        } 

        if (data_pkt->len > 0) 
        {
            UINT32 written = file_write(sess->fp, data_pkt->data, data_pkt->len);
            if (written != data_pkt->len) 
            {
                syslog(LOG_ERR ,"[WRQ] File write error for first block: wrote %d of %d bytes\n", 
                      written, data_pkt->len);
                free(recv_buf);
                free(data_pkt);
                return false;
            } 
            
            sess->bytes_transferred += data_pkt->len;
        }
        
        if (!tftp_send_ack(sess, 1)) 
        {
            syslog(LOG_ERR ,"[WRQ] Failed to send ACK(1) for first data block\n");
            free(recv_buf);
            free(data_pkt);
            return false;
        } 
        
        sess->client_addr = src_addr;
        sess->cur_block = 1;
        
        free(recv_buf);
        free(data_pkt);
        return true;
    }
    
    free(recv_buf);
    free(data_pkt);
    return false;
}

bool wait_for_data(session_t *sess, tftp_data_pkt_t *data_pkt, 
                   struct sockaddr_in *src_addr, uint16_t expected_block,
                   uint8_t *recv_buf)
{
    if (!sess || !data_pkt || !src_addr || !recv_buf) 
    {
        return false;
    }
    
    int srclen, len, ret;
    size_t skip = OPCODE_SIZE + BLOCK_NUM_SIZE;
    fd_set readfds;
    struct timeval tv;
    bool result = false;
	tftp_opcode_t opcode;
    
    if (sess->state == STATE_ERROR || sess->state == STATE_DONE) 
    {
        syslog(LOG_ERR ,"[WRQ] ERROR: Session in terminal state\n");
        return false;
    } 
    
    if (sess->sockfd < 0) 
    {
        syslog(LOG_ERR ,"[WRQ] ERROR: Invalid session socket\n");
        return false;
    } 
    
    if(!is_network_interface_available(sess->sockfd))
	{
		syslog(LOG_ERR ,"The session socket is down\n");
		if(!recreate_socket(sess))
		{
			syslog(LOG_ERR ,"Fail to recreate The listener request socket\n");
			return false;
		}
	}
    
    srclen = sizeof(struct sockaddr_in);
    FD_ZERO(&readfds);
    FD_SET(sess->sockfd, &readfds);
    tv.tv_sec = sess->timeout_s;
    tv.tv_usec = 0;

    ret = select(sess->sockfd + 1, &readfds, NULL, NULL, &tv);
    
    if (ret <= 0) 
    {
        syslog(LOG_ERR ,"[WRQ] Timeout or Error waiting for DATA(%d) after %d seconds\n", 
              expected_block, sess->timeout_s);
        return false;
    } 

    len = recvfrom(sess->sockfd, recv_buf, sess->blksize + 4, 0,
                         (struct sockaddr *)src_addr, &srclen);
    
    if (len < skip) 
    {
        syslog(LOG_ERR ,"[WRQ] Short packet received (%d bytes)\n", len);
        return false;
    } 
    
    if (src_addr->sin_port != sess->client_addr.sin_port)
	{
		tftp_send_error(sess->sockfd, src_addr, TFTP_ERR_UNKNOWN_TID, "Unknown TID");
		return false;
	} 

    memset(data_pkt, 0, sizeof(tftp_data_pkt_t));
    
    if (!tftp_parse_request_packet(recv_buf, len, &opcode, data_pkt)) 
    {
        syslog(LOG_ERR ,"[WRQ] Failed to parse received packet\n");
        return false;
    }
    
    if (opcode != OPCODE_DATA || data_pkt->block != expected_block) 
    {
        syslog(LOG_ERR ,"[WRQ] Expected DATA(%d), got opcode=%d\n", expected_block, opcode);
        return false;
    } 
    
    return true;
}


void tftp_rrq_worker(int session_index)
{
    bool ack_received = false;
    bool last_block_sent = false;
    bool transfer_active = true;
    int retries_left;
    UINT32 nread = 0;
    size_t skip = OPCODE_SIZE + BLOCK_NUM_SIZE;
    
    if (session_index < 0 || session_index >= MAX_SESSIONS) 
    {
        syslog(LOG_ERR ,"[RRQ] ERROR: Invalid session index: %d\n", session_index);
        return;
    }

    session_t *sess = acquire_session(session_index);
    if (!sess) 
    {
        syslog(LOG_ERR ,"[RRQ] ERROR: Failed to acquire session %d\n", session_index);
        return;
    }

    retries_left = sess->cfg.retries;

    if (sess->sockfd < 0) 
    {
        syslog(LOG_ERR ,"[RRQ] ERROR: Invalid socket %d\n", sess->sockfd);
        release_session(sess);
        return;
    }

    uint8_t *data_buf = (uint8_t *)malloc(sess->blksize + skip);
    if (!data_buf)
    {
        syslog(LOG_ERR ,"[RRQ] ERROR: Memory allocation failed\n");
        release_session(sess);
        return;
    }

    sess->fp = file_open(sess->filename, "r", NULL);
    if (!sess->fp)
    {
        syslog(LOG_ERR ,"[RRQ] ERROR: File not found: %s\n", sess->filename);
        tftp_send_error(sess->sockfd, &sess->original_client, TFTP_ERR_FILE_NOT_FOUND, "File not found");
        free(data_buf);
        sess->state = STATE_ERROR;
        release_session(sess);
        return;
    }
    
    if (sess->opt_blksize || sess->opt_timeout || sess->opt_tsize)
    {
        ack_received = handle_rrq_oack_negotiation(sess, &retries_left);
    }
    else
    {
        ack_received = send_first_data_packet(sess);  
    }
    
    if (!ack_received)
    {
        syslog(LOG_ERR ,"[RRQ] Failed to establish session, no retries left\n");
        if (sess->fp) 
        {
            file_close(sess->fp);
            sess->fp = NULL;
        }
        free(data_buf);
        sess->state = STATE_ERROR;
        tftp_send_error(sess->sockfd, &sess->client_addr, TFTP_ERR_UNDEFINED, "Session establishment failed");
        release_session(sess);
        return;
    }
        
    sess->state = STATE_TRANSFER;
    sess->retries_left = sess->cfg.retries;
    retries_left = sess->retries_left;

    while (transfer_active)
    {
        if (sess->state != STATE_TRANSFER) 
        {
            syslog(LOG_ERR ,"[RRQ] Session state changed to %d, exiting transfer loop\n", sess->state);
            break;
        }
        
        if (!sess->fp) 
        {
            syslog(LOG_ERR ,"[RRQ] ERROR: File pointer is NULL\n");
            break;
        }

        if (sess->retries_left == sess->cfg.retries)
        {
        	memset(data_buf, 0, sess->blksize + skip);
            nread = file_read(sess->fp, data_buf + skip, sess->blksize);
            
            sess->cur_block++;
            
            uint16_t opcode = htons(OPCODE_DATA);
            uint16_t block  = htons(sess->cur_block);
            memcpy(data_buf, &opcode, OPCODE_SIZE);
            memcpy(data_buf + OPCODE_SIZE, &block, BLOCK_NUM_SIZE);

            last_block_sent = (nread < sess->blksize);
        }
        
        ssize_t sent = sendto(sess->sockfd, data_buf, nread + skip, 0,
                                     (struct sockaddr *)&sess->client_addr, 
                                     sizeof(sess->client_addr));
        if (sent < 0)
        {
        	if(!is_network_interface_available(sess->sockfd))
        	{
        		syslog(LOG_ERR ,"[RRQ] sendto() failed for block %d, errno=0x%x\n", sess->cur_block, errnoGet());
        		if(sess->retries_left == 0)
        		{
        			transfer_active = false;
        			break;
				}
				else if(!recreate_socket(sess))
				{
					sess->retries_left--;
					continue;
				}
			}
        }

        if (!wait_for_ack(sess, sess->cur_block))
        {
            if (sess->retries_left == 0)
            {
                transfer_active = false;
                break;
            }
            
            sess->retries_left--;
            continue; 
        }
        
        sess->retries_left = sess->cfg.retries;

        if (last_block_sent)
        {
            syslog(LOG_ERR ,"[RRQ] Final block acknowledged - transfer complete\n");
            transfer_active = false;
            break;
        }
    }

    syslog(LOG_NOTICE ,"[RRQ] Transfer complete for %s \n", sess->filename);

    if (sess->fp)
    {
        file_close(sess->fp);
        sess->fp = NULL;
    }
    sess->state = STATE_DONE;
    
    free(data_buf);
    
    release_session(sess);
}

bool handle_rrq_oack_negotiation(session_t *sess, int *retries_left) 
{
    while (*retries_left > 0) 
    {
        (*retries_left)--;
        
        if (!send_oack(sess)) 
        {
            syslog(LOG_ERR ,"[RRQ] Failed to send OACK (retries left: %d)\n", *retries_left);
            continue;
        }
              
        if (wait_for_ack(sess, 0))  
        {
            return true;
        } 
    }
    
    sess->cur_block = 0;
    
    return false;
}

bool send_first_data_packet(session_t *sess) 
{
    if (!sess || !sess->fp || sess->sockfd < 0)
        return false;

    size_t skip = OPCODE_SIZE + BLOCK_NUM_SIZE;
    size_t sent;
    uint16_t opcode, block;
    UINT32 nread;
    int retry_count = 0;
    const int max_retries = sess->cfg.retries;

    uint8_t *data_buf = (uint8_t *)malloc(sess->blksize + skip);
    if (!data_buf) 
    {
        syslog(LOG_ERR, "[RRQ] Failed to allocate buffer for first data packet\n");
        return false;
    }

    nread = file_read(sess->fp, data_buf + skip, sess->blksize); 
    
    opcode = htons(OPCODE_DATA);
    block = htons(1);
    memcpy(data_buf, &opcode, OPCODE_SIZE);
    memcpy(data_buf + OPCODE_SIZE, &block, BLOCK_NUM_SIZE);

    while (retry_count < max_retries) 
    {
        sent = sendto(sess->sockfd, data_buf, nread + skip, 0, 
                        (struct sockaddr *)&sess->original_client, 
                        sizeof(sess->original_client));

        if (sent < 0)
        {
            int err = errnoGet();
            syslog(LOG_ERR, "[RRQ] Failed to send first DATA packet (attempt %d/%d), errno=0x%x\n", 
                   retry_count + 1, max_retries, err);
            
            if (!is_network_interface_available(sess->sockfd)) 
            {
                syslog(LOG_WARNING, "[RRQ] Network interface issue detected, recreating socket\n");
                if (!recreate_socket(sess)) 
                {
                    syslog(LOG_ERR, "[RRQ] Failed to recreate socket, retrying...\n");
                }
            }
            
            retry_count++;
            continue;
        }
        else 
        {
            sess->client_addr.sin_port = sess->original_client.sin_port;
            sess->cur_block = 1;
            
            bool ack_received = wait_for_ack(sess, 1);
            
            if (ack_received) 
            {
                free(data_buf);
                return true;
            }
            else 
            {
                syslog(LOG_ERR, "[RRQ] waiting for ACK(1) (attempt %d/%d)\n", 
                       retry_count + 1, max_retries);
                retry_count++;
                
                if (retry_count < max_retries) 
                {
                    syslog(LOG_INFO, "[RRQ] Retrying first DATA packet...\n");
                    continue;
                }
            }
        }
    }

    syslog(LOG_ERR, "[RRQ] Failed to send first DATA packet after %d attempts\n", max_retries);
    free(data_buf);
    return false;
}

bool send_oack(session_t *sess)
{
    if (!sess || sess->sockfd < 0) 
        return false;

    uint8_t packet_buf[MAX_REQSIZE];
    uint8_t *p = packet_buf;
    int options_sent = 0;
    size_t nlen, vlen, packet_len, sent;

    *(uint16_t*)p = htons(OPCODE_OACK);
    p += OPCODE_SIZE;

    int i;
    for(i = 0; i < sess->opt_count && (p - packet_buf) < MAX_REQSIZE; i++) {
        const char *name = sess->options[i].name;
        const char *value = sess->options[i].value;
                
        nlen = strnlen(name, MAX_OPTION_LEN);
        vlen = strnlen(value, MAX_OPTION_LEN);
        
        if (nlen == 0 || vlen == 0) 
            continue;
            
        if ((p - packet_buf) + nlen + vlen + OPCODE_SIZE >= MAX_REQSIZE) 
            break;

        memcpy(p, name, nlen);
        p += nlen;
        *p++ = '\0';
        
        memcpy(p, value, vlen);
        p += vlen;
        *p++ = '\0';
        
        options_sent++;
    }

    packet_len = p - packet_buf;

    sent = sendto(sess->sockfd, packet_buf, packet_len, 0,
                            (struct sockaddr *)&sess->original_client, 
                            sizeof(sess->original_client));
        
    if (sent < 0)
    {
    	if(!is_network_interface_available(sess->sockfd))
    	{
			syslog(LOG_ERR ,"[RRQ] sendto() failed for OACK due to interface failure, errno=0x%x\n", errnoGet());
			if(!recreate_socket(sess))
			{
				return false;
			}
		}
		return false;
    }

    return true;
}

bool wait_for_ack(session_t *sess, uint16_t expected_block)
{
    if (!sess) return false;

    int len;
    struct timeval tv;
    uint8_t ack_buf[MAX_ACKSIZE];
    struct sockaddr_in src;
    int srclen = sizeof(src);
    uint16_t opcode, block;
    
    if (sess->sockfd < 0) return false;
    
    if(!is_network_interface_available(sess->sockfd))
	{
		syslog(LOG_ERR ,"[RRQ] sendto() failed for ACK due to interface failure, errno=0x%x\n", errnoGet());
		if(!recreate_socket(sess))
		{
			return false;
		}
	}

    fd_set readfds;
    FD_ZERO(&readfds);
    FD_SET(sess->sockfd, &readfds);
    tv.tv_sec = sess->timeout_s;
    tv.tv_usec = 0;
    
    if (select(sess->sockfd + 1, &readfds, NULL, NULL, &tv) <= 0) 
    {
        return false;
    }

    len = recvfrom(sess->sockfd, ack_buf, sizeof(ack_buf), 0,
                         (struct sockaddr *)&src, &srclen);
    
    if (len != ACK_PKT_SIZE) 
        return false;
        
    if (src.sin_port != sess->client_addr.sin_port) 
    {
    	tftp_send_error(sess->sockfd, &src, TFTP_ERR_UNKNOWN_TID, "Unknown TID");
		return false;
	}
	
    opcode = ntohs(*(uint16_t*)ack_buf);
    block = ntohs(*(uint16_t*)(ack_buf + 2));
    
    if (opcode != OPCODE_ACK || block != expected_block) 
        return false;   

    sess->client_addr = src;

    return true;
}

void tftp_send_error(int sockID, const struct sockaddr_in *client, uint16_t code, const char *msg)
{
    if (sockID < 0 || client == NULL || msg == NULL)
        return;

    tftp_err_pkt_t pkt;

    pkt.opcode = htons(OPCODE_ERR);
    pkt.code   = htons(code);

    strncpy(pkt.msg, msg, MAX_ERRMSG_LEN - 1);
    pkt.msg[MAX_ERRMSG_LEN - 1] = '\0';  

    size_t packet_len = OPCODE_SIZE + ERRCODE_SIZE + strlen(pkt.msg) + 1;
    
    ssize_t sent = sendto(sockID, &pkt, packet_len, 0, (struct sockaddr *)client, sizeof(*client));
    if (sent < 0)
    {
        syslog(LOG_ERR ,"[TFTP] ERROR send failed: code=%u, msg='%s', errno=0x%x\n",
              code, msg, errnoGet());
    }
}

bool find_existing_session(struct sockaddr_in *client, tftp_req_pkt_t *pkt)
{
    if (!client || !pkt)
        return false;

    session_metadata_t *sess = NULL;
    int i;
    bool found = false;
    op_t req_op;
    bool same_ip, same_port, same_op, same_file;
    
    if(pkt->opcode == OPCODE_RRQ)
    {
    	req_op = OP_READ;
	}
	else if(pkt->opcode == OPCODE_WRQ)
	{
		req_op = OP_WRITE;
	}
	else
	{
		syslog(LOG_ERR, "[TFTP] Invalid or unsupported TFTP request received\n");
		return false;
	}

    semTake(session_table_sem, WAIT_FOREVER);
    for (i = 0; i < MAX_SESSIONS; i++)
    {
        if (session_table[i])
        {
            sess = session_table[i];
            
            same_ip = (sess->client_addr.sin_addr.s_addr == client->sin_addr.s_addr);
            same_port = (sess->client_addr.sin_port == client->sin_port);
            same_op = (sess->op == req_op);
            same_file = (strncmp(sess->filename, pkt->filename, MAX_FILENAME) == 0);
            
            if (same_ip && same_port && same_op && same_file)
            {
                found = true;
                syslog(LOG_ERR, "[TFTP] Duplicate request detected\n");
                break;
            }
        }
    }
    semGive(session_table_sem);

    return found;
}

bool tftp_check_concurrency(op_t op)
{
    bool allowed = false;

    semTake(concurrency_sem, WAIT_FOREVER);

    if (op == OP_READ)
    {
        if (active_reads < MAX_CONCURRENT_READS && active_writes == 0)
        {
            allowed = true;
        }
    }
    else if (op == OP_WRITE)
    {
        if (active_reads == 0 && active_writes == 0)
        {
            allowed = true;
        }
    }

    semGive(concurrency_sem);
    return allowed;
}

session_metadata_t *create_session_metadata(tftp_req_pkt_t *pkt, struct sockaddr_in *client)
{
    if (!pkt || !client)
        return NULL;
    
    bool inserted = false;
    int i;
    
    session_metadata_t *meta = (session_metadata_t*)malloc(sizeof(session_metadata_t));
    if (!meta)
    {
        syslog(LOG_ERR, "[TFTP] Failed to allocate memory for session metadata\n");
        return NULL;
    }
    memset(meta, 0, sizeof(session_metadata_t));
    
    meta->req_pkt = *pkt;  
    meta->op = (pkt->opcode == OPCODE_RRQ) ? OP_READ : OP_WRITE;
    meta->client_addr = *client;
    strncpy(meta->filename, pkt->filename, MAX_FILENAME - 1);
    meta->filename[MAX_FILENAME - 1] = '\0';
    
    meta->req_pkt.opt_count = pkt->opt_count;
    for (i = 0; i < pkt->opt_count && i < MAX_OPTIONS; i++)
    {
        strncpy(meta->options[i].name, pkt->options[i].name, MAX_OPTION_LEN - 1);
        meta->options[i].name[MAX_OPTION_LEN - 1] = '\0';
        
        strncpy(meta->options[i].value, pkt->options[i].value, MAX_OPTION_LEN - 1);
        meta->options[i].value[MAX_OPTION_LEN - 1] = '\0';
    }
    
    semTake(session_table_sem, WAIT_FOREVER);
    for (i = 0; i < MAX_SESSIONS; i++)
    {
        if (!session_table[i])
        {
            meta->session_index = i;
            session_table[i] = meta;
            inserted = true;
            break;
        }
    }
    semGive(session_table_sem);

    if (!inserted)
    {
        syslog(LOG_ERR, "[TFTP] No space in session table\n");
        free(meta);
        return NULL;
    }

    return meta;
}

session_t *allocate_session(tftp_req_pkt_t *pkt, struct sockaddr_in *client)
{
    if (!pkt || !client)
        return NULL;

    session_t *sess = NULL;
        
    sess = (session_t *)malloc(sizeof(session_t));
    if (!sess)
    {
        syslog(LOG_ERR ,"[TFTP] Failed to allocate memory for session\n");
        return NULL;
    }
    memset(sess, 0, sizeof(session_t));
    
    sess->op = (pkt->opcode == OPCODE_RRQ) ? OP_READ : OP_WRITE;
    strncpy(sess->filename, pkt->filename, MAX_FILENAME - 1);
    sess->filename[MAX_FILENAME - 1] = '\0';
    sess->client_addr = *client;
    sess->state = STATE_INIT;
    sess->sockfd = -1;
    
    semTake(config_sem, WAIT_FOREVER);
    sess->cfg = global_config;
    sess->retries_left = sess->cfg.retries;
    semGive(config_sem);
    
    sess->cur_block = 0;
    sess->bytes_transferred = 0;
    sess->opt_count = pkt->opt_count;
    sess->oack_needed = false;
    sess->fp = NULL;
    sess->blksize = DEFAULT_BLKSIZE;
    sess->timeout_s = sess->cfg.timeout_s; 
    sess->tsize = 0;
    sess->opt_blksize = false;
    sess->opt_timeout = false;
    sess->opt_tsize = false;
    
    int j;
    for (j = 0; j < pkt->opt_count && j < MAX_OPTIONS; j++)
	{
	    strncpy(sess->options[j].name, pkt->options[j].name, MAX_OPTION_LEN - 1);
	    sess->options[j].name[MAX_OPTION_LEN - 1] = '\0';
	
	    strncpy(sess->options[j].value, pkt->options[j].value, MAX_OPTION_LEN - 1);
	    sess->options[j].value[MAX_OPTION_LEN - 1] = '\0';
	
	    if (strcmp(pkt->options[j].name, "blksize") == 0)
	    {
	        sess->opt_blksize = true;
	
	        int blksize = atoi(pkt->options[j].value);
	        if (blksize < MIN_BLKSIZE || blksize > MAX_BLKSIZE)
	        {
	            syslog(LOG_ERR, "[TFTP] Invalid blksize: %d, using default: %d\n", 
	                   blksize, sess->blksize);
	            blksize = sess->blksize;  
	        }
	        sess->blksize = blksize;
	
	        snprintf(sess->options[j].value, MAX_OPTION_LEN, "%d", sess->blksize);
	    }
	
	    else if (strcmp(pkt->options[j].name, "timeout") == 0)
	    {
	        sess->opt_timeout = true;
	
	        int timeout = atoi(pkt->options[j].value);
	        if (timeout < MIN_TIMEOUT || timeout > MAX_TIMEOUT || timeout * sess->cfg.retries > 255)
	        {
	            syslog(LOG_ERR, "[TFTP] Invalid timeout: %d, using default: %d\n", 
	                   timeout, sess->timeout_s);
	                   
	            timeout = sess->timeout_s;
	        }
	        sess->timeout_s = timeout;
	
	        snprintf(sess->options[j].value, MAX_OPTION_LEN, "%d", sess->timeout_s);
	    }
	
	    else if (strcmp(pkt->options[j].name, "tsize") == 0)
	    {
	        sess->opt_tsize = true;
	
	        UINT32 tsize = (UINT32)atoi(pkt->options[j].value);
	
	        if (pkt->opcode == OPCODE_RRQ)
	        {
	            if (tsize == 0)
	            {
	                sess->tsize = calculate_filesize(sess);
	                syslog(LOG_INFO, "[TFTP] File size for RRQ: %u bytes\n", sess->tsize);
	            }
	            else
	            {
	                sess->tsize = tsize;
	            }
	        }
	        else if (pkt->opcode == OPCODE_WRQ)
	        {
	            sess->tsize = tsize;
	            syslog(LOG_INFO, "[TFTP] Expected WRQ file size: %u bytes\n", sess->tsize);
	        }
	
	        snprintf(sess->options[j].value, MAX_OPTION_LEN, "%u", sess->tsize);
	    }
	    else
	    {
	        syslog(LOG_WARNING, "[TFTP] Unknown option: %s=%s (ignored)\n",
	               pkt->options[j].name, pkt->options[j].value);
	    }
	}
    
    
    if (!create_session_socket(sess))
    {
    	syslog(LOG_ERR ,"[SOCKET] Cannot create session socket\n");
        free(sess);
        return NULL;
    }

    semTake(concurrency_sem, WAIT_FOREVER);
    if (sess->op == OP_READ)
        active_reads++;
    else
        active_writes = 1;
    semGive(concurrency_sem);

    return sess;
}

UINT32 calculate_filesize(session_t *sess)
{
    UINT32 filesize = 0;
    FCB_POINT *fp = NULL;

    if (!sess || !sess->filename)
        return 0;

    if (!IsFileExist((char *)sess->filename)) 
	{
        syslog(LOG_ERR, "TFTP: File does not exist: %s", sess->filename);
        return 0;
    }

    fp = file_open((UINT8 *)sess->filename, "r", NULL);
    if (fp == NULL) 
	{
        syslog(LOG_ERR, "TFTP: Failed to open file for size check: %s", sess->filename);
        return 0;
    }

    filesize = getfilelen(fp);
    file_close(fp);

    if (filesize == 0) 
	{
        syslog(LOG_ERR, "TFTP: File size is zero: %s", sess->filename);
    }

    return filesize;
}

bool create_session_socket(session_t *sess)
{
    if (!sess)
        return false;

    sess->sockfd = socket(AF_INET, SOCK_DGRAM, 0);
    if (sess->sockfd < 0)
    {
        syslog(LOG_ERR ,"[TFTP] Failed to create session socket\n");
        return false;
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = 0;
    addr.sin_addr.s_addr = INADDR_ANY;

    if (bind(sess->sockfd, (struct sockaddr *)&addr, sizeof(addr)) < 0)
    {
        syslog(LOG_ERR ,"[TFTP] Failed to bind session socket\n");
        close(sess->sockfd);
        sess->sockfd = -1;
        return false;
    }

    int addrlen = sizeof(addr);
    if (getsockname(sess->sockfd, (struct sockaddr *)&addr, &addrlen) == 0)
    {
        sess->server_port = ntohs(addr.sin_port);
    }
    else
    {
        syslog(LOG_ERR ,"[TFTP] Failed to get socket port\n");
        close(sess->sockfd);
        sess->sockfd = -1;
        return false;
    }

    return true;
}

session_t *acquire_session(int session_index)
{
    if (session_index < 0 || session_index >= MAX_SESSIONS)
        return NULL;
    
    session_t *sess = NULL;
    tftp_req_pkt_t req_pkt;
    struct sockaddr_in client_addr;
    bool metadata_found = false;
    
    semTake(session_table_sem, WAIT_FOREVER);
    
    if (session_table[session_index] != NULL)
    {
        session_metadata_t *meta = session_table[session_index];
        memcpy(&req_pkt, &meta->req_pkt, sizeof(tftp_req_pkt_t));
        memcpy(&client_addr, &meta->client_addr, sizeof(struct sockaddr_in));
        metadata_found = true;
    }
    
    semGive(session_table_sem);
    
    if (!metadata_found)
    {
        syslog(LOG_ERR, "[TFTP] No metadata found for session index %d\n", session_index);
        return NULL;
    }
    
    sess = allocate_session(&req_pkt, &client_addr);
    if(!sess)
    {
        syslog(LOG_ERR, "[TFTP] Session allocation failed for index %d\n", session_index);
        return NULL;
    }
    sess->original_client = client_addr;
    sess->session_index = session_index;
    
    return sess;
}

void release_session(session_t *sess)
{
    if (!sess) 
    {
        syslog(LOG_ERR, "[SESSION] ERROR: Attempt to release NULL session\n");
        return;
    }

    semTake(session_table_sem, WAIT_FOREVER);
    free(session_table[sess->session_index]);
    session_table[sess->session_index] = NULL;
    semGive(session_table_sem);
    
    free_session(sess);

}

void free_session(session_t *sess)
{
    if (!sess) 
    {
        syslog(LOG_ERR ,"[FREE] WARNING: Attempt to free NULL session\n");
        return;
    }
    
    sess->state = STATE_DONE;  

    if (sess->sockfd >= 0) 
    {
        close(sess->sockfd);
        sess->sockfd = -1;
    }

    if (sess->fp) 
    {
        file_close(sess->fp);
        sess->fp = NULL;
    }
    
    char filename[MAX_FILENAME];
    strncpy(filename, sess->filename, MAX_FILENAME-1);
    filename[MAX_FILENAME-1] = '\0';
    
    semTake(concurrency_sem, WAIT_FOREVER);
    if (sess->op == OP_READ && active_reads > 0) 
    {
        active_reads--;
    } 
    else if (sess->op == OP_WRITE && active_writes > 0) 
    {
        active_writes = 0;
    }
    semGive(concurrency_sem);

    memset(sess, 0, sizeof(session_t));
    free(sess);
}

bool start_session_task(session_metadata_t *meta)
{
    if (!meta)
        return false;

    TASK_ID id = NULL;
    int sockID;

    switch (meta->op)
    {
    case OP_READ:
        id = taskSpawn( "tftpRRQ" , TASK_PRIORITY, 0, STACK_SIZE,
            (FUNCPTR)tftp_rrq_worker, (int)meta->session_index, 0, 0, 0, 0, 0, 0, 0, 0, 0);
        break;

    case OP_WRITE:
        id = taskSpawn("tftpWRQ", TASK_PRIORITY, 0, STACK_SIZE,
            (FUNCPTR)tftp_wrq_worker, (int)meta->session_index, 0, 0, 0, 0, 0, 0, 0, 0, 0);
        break;

    default:
        syslog(LOG_ERR ,"[TFTP] Invalid operation type in session task start!\n");
        free(meta);
        return false;
    }

    if (id == ERROR)
    {
        syslog(LOG_ERR ,"[TFTP] Failed to create session worker task (errno=0x%x)\n", errnoGet());
        free(meta);
        return false;
    }

    meta->id = id;

    return true;
}

bool is_network_interface_available(int sockfd)
{
    if (sockfd < 0) 
	{
        return false;
    }
    
    struct sockaddr_in test_addr;
    size_t addrlen = sizeof(test_addr);
    
    int error = 0;
    int len = sizeof(error);
    
    if (getsockname(sockfd, (struct sockaddr *)&test_addr, &addrlen) < 0) 
	{
        return false;
    }
    
    if (getsockopt(sockfd, SOL_SOCKET, ERROR, &error, &len) < 0) 
	{
        return false;  
    }
    
    return true;
}

bool recreate_socket(session_t *sess)
{
	int server_port  = sess->server_port;
	
    sess->sockfd = socket(AF_INET, SOCK_DGRAM, 0);
    if (sess->sockfd < 0)
    {
        syslog(LOG_ERR ,"[TFTP] Failed to create session socket\n");
        return false;
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(server_port);
    addr.sin_addr.s_addr = INADDR_ANY;

    if (bind(sess->sockfd, (struct sockaddr *)&addr, sizeof(addr)) < 0)
    {
        syslog(LOG_ERR ,"[TFTP] Failed to bind session socket\n");
        close(sess->sockfd);
        sess->sockfd = -1;
        return false;
    }

    int addrlen = sizeof(addr);
    if (getsockname(sess->sockfd, (struct sockaddr *)&addr, &addrlen) == 0)
    {
        sess->server_port = ntohs(addr.sin_port);
    }
    else
    {
        syslog(LOG_ERR ,"[TFTP] Failed to get socket port\n");
        close(sess->sockfd);
        sess->sockfd = -1;
        return false;
    }

    return true;
}
