# TFTP (Trivial File Transfer Protocol) Implementation

A robust TFTP server implementation designed for embedded systems based on RFC1350, supporting both read and write operations with extended options.

## Overview

This TFTP implementation provides a reliable file transfer protocol server with support for standard TFTP operations (RRQ/WRQ) and extended options as defined in RFC 2347, RFC 2348, and RFC 2349. The implementation is particularly suited for embedded systems and includes comprehensive error handling and session management.

## Features

### Core Protocol Support
- **RRQ (Read Request)** - File download operations
- **WRQ (Write Request)** - File upload operations
- **Error Handling** - Comprehensive error reporting and recovery
- **Duplicate Request Detection** - Prevents duplicate transfers

### Extended Options (RFC 2347/2348/2349)
- **Blksize** - Custom block size negotiation (512-65464 bytes)
- **Timeout** - Configurable timeout per session
- **Tsize** - Transfer size specification
- **OACK** - Option acknowledgment support

### Advanced Features
- **Concurrent Session Management** - Multiple read sessions with exclusive write access
- **Network Resilience** - Automatic socket recovery and interface monitoring
- **Memory Management** - Efficient session allocation and cleanup
- **Security** - Filename sanitization and session validation

### Key Components

- **Listener Task**: Handles incoming TFTP requests and spawns worker tasks
- **Session Management**: Manages concurrent transfers with configurable limits
- **Worker Tasks**: Separate tasks for RRQ and WRQ operations
- **Configuration System**: Runtime-configurable parameters
