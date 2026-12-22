// scsender.py: the ScSend interface the SC handler uses, over nebio's SC
// (OSC) link.
#pragma once

#include <string>
#include <vector>

#include "classlogger.h"
#include "pyvalue.h"

namespace neb {

class ScSend {
public:
    bool synthIsUpStatus();
    bool waitSynthIsUp(double timeout);  // true as soon as sclang sent /neb/sc/up
    void setSynthIsDown();
    void pingLoaded();
    void connectSender();
    // Nebulae's own messages (SCLANG_RESERVED) as /sclang/<name>, always sent.
    void sendSclang(const std::string &name, int value = 0);
    bool startListener();
    void addResiver(const std::string &address);  // only /neb/sc/up is handled
    void close();
    bool is_connected();
    void close_client();
    void close_server();

private:
    Logger log_{"ScSend"};
};

}  // namespace neb
