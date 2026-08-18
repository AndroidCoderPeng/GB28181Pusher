//
// Created by Administrator on 2026/8/16.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_OBSERVER_MEDIA_OBSERVER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_OBSERVER_MEDIA_OBSERVER_HPP_

#include "eXosip2/eX_setup.h"
#include <string>

class MediaObserver {
public:
    virtual ~MediaObserver() = default;

    virtual void on_start_push_stream(eXosip_event_t *event) = 0;

    virtual void init_audio_receiver(const std::string &source_id,
                                     const std::string &target_id) = 0;

    virtual void on_start_receive_audio(eXosip_event_t *event) = 0;

    virtual void on_media_closed(int cid) = 0;
};

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_OBSERVER_MEDIA_OBSERVER_HPP_
