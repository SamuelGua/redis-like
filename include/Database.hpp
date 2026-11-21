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

Database::Database()
{
}

Database::~Database()
{
}

bool Database::parse(std::vector<std::string> &args, Conn &conn) {
    Buffer &in = conn.incoming;
    const uint8_t *buf = in.data();
    size_t end = in.size(); 

    if (end < 1) {
        return false;
    }

    // Donnees incomplète ou mauvaise on ferme la connexion
    if (buf[0] != '*') {
        conn.want_close = true;
        return false;
    }

   size_t crlf = find_crlf(buf, 1, end);
    if (crlf == SIZE_MAX) {
        return false;
    }

    long nbArgs = 0;
    auto r = std::from_chars((const char *)buf + 1, (const char *)buf + crlf, nbArgs);
    if (r.ec != std::errc() || nbArgs < 0 || nbArgs > 65536) {
        conn.want_close = true;
        return false;
    }

    size_t pos = crlf + 2;
    args.reserve(nbArgs);

    for (long i = 0; i < nbArgs; i++) {
        if (pos >= end)   {
            return false;        
        }

        if (buf[pos] != '$') {
            conn.want_close = true;
            return false;
        }
        size_t lcrlf = find_crlf(buf, pos + 1, end);
        if (lcrlf == SIZE_MAX) {
            return false;
        } 

        long len = 0;
        auto r2 = std::from_chars((const char *)buf + pos + 1, (const char *)buf + lcrlf, len);
        if (r2.ec != std::errc() || len < 0) {
            conn.want_close = true;
            return false;
        }

        size_t data_start = lcrlf + 2;
        if (data_start + (size_t)len + 2 > end) return false;  // données incomplètes

        args.emplace_back((const char *)buf + data_start, (size_t)len);
        pos = data_start + len + 2; 
    }

    Buffer::buf_consume(conn.incoming, pos);
    return true;
}

bool Database::execute(Conn &conn) {
    std::vector<std::string> args;
    if (parse(args, conn) == false || args.size() < 1) {
        return false;
    }
    Buffer &out = conn.outgoing;
    if (args[0] == "PING") {
        cmd_ping(out);
    } else if (args[0] == "GET" && args.size() == 2) {
        cmd_get(args, out);
    } else if (args[0] == "DEL" && args.size() == 2) {
        cmd_del(args, out);
    } else if (args[0] == "SET" && args.size() == 3) {
        cmd_set(args, out);
    }
    else {
        reply_err(out, "unknown command");
    }
    return true;
}

// === CMD ===

void Database::cmd_ping(Buffer &out) {
    reply_pong(out);
}

void Database::cmd_set(const std::vector<std::string> &args, Buffer &out) {
    if (args.size() != 3) {
        reply_err(out, "wrong number of arguments for 'set'");
        return ;
    }

    data[args[1]] = args[2];
    reply_ok(out);
}

void Database::cmd_get(const std::vector<std::string> &args, Buffer &out) {
    if (args.size() != 2) {
        reply_err(out, "wrong number of arguments for 'get'");
        return ;
    }
    auto it = data.find(args[1]);
    if (it == data.end()) {
        reply_nil(out);
        return ;
    }
    reply_value(out, it->second);
}

void Database::cmd_del(const std::vector<std::string> &args, Buffer &out) {
    if (args.size() != 2) {
        reply_err(out, "wrong number of arguments for 'del'");
        return ;
    }
    data.erase(args[1]);
    reply_ok(out);
}


// === REPLY ===

void Database::reply_ok(Buffer &out) {
    Buffer::buf_append(out, (const uint8_t *)"+OK\r\n", 5);
}
void Database::reply_nil(Buffer &out) {
    Buffer::buf_append(out, (const uint8_t *)"$-1\r\n", 5);
}

void Database::reply_err(Buffer &out, const std::string &m) {
    std::string msg = "-ERR " + m + "\r\n";
    Buffer::buf_append(out, (const uint8_t *)msg.data(), msg.size());
}

void Database::reply_value(Buffer &out, const std::string &m) {
    std::string msg = "$" + std::to_string(m.size()) + "\r\n" + m + "\r\n";
    Buffer::buf_append(out, (const uint8_t *)msg.data(), msg.size());
}


void Database::reply_pong(Buffer &out) {
    const char *msg = "+PONG\r\n";
    Buffer::buf_append(out, (const uint8_t *)msg, strlen(msg));
}

void Database::reply_int(Buffer &out, size_t n) {
    std::string msg = ":" + std::to_string(n) + "\r\n";
    Buffer::buf_append(out, (const uint8_t *)msg.data(), msg.size());
}




size_t Database::find_crlf(const uint8_t *buf, size_t from, size_t end) {
    for (size_t i = from; i + 1 < end; i++)
        if (buf[i] == '\r' && buf[i + 1] == '\n')
            return i;
    return SIZE_MAX;
}

#endif