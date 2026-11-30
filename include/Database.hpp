#ifndef DATABASE_H
#define DATABASE_H

#include <map>
#include <string>
#include <vector>
#include <string.h>
#include <charconv>
#include "Conn.hpp"

enum class CMD {
    SET,
    GET,
    DEL,
    PING,
    ERROR
};

class Database
{
private:
    std::map<std::string, std::string> data;
    // CMD

    void cmd_ping(Buffer &out);
    void cmd_set(const std::vector<std::string> &args, Buffer &out);
    void cmd_get(const std::vector<std::string> &args, Buffer &out);
    void cmd_del(const std::vector<std::string> &args, Buffer &out);
    
    // REPLY
    void reply_err(Buffer &out, const std::string &m);
    void reply_ok(Buffer &out);
    void reply_nil(Buffer &out);
    void reply_int(Buffer &out, size_t number);
    void reply_value(Buffer &out, const std::string &m);
    void reply_pong(Buffer &out);

    
public:
    Database();
    ~Database();
    bool execute(Conn &conn);
    bool parse(std::vector<std::string> &args, Conn &conn);

    // UTILS
    static size_t find_crlf(const uint8_t *buf, size_t from, size_t end);
};

#endif