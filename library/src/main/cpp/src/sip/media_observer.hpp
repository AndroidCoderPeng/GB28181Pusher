//
// Created by Administrator on 2026/8/16.
//

#ifndef GB28181PUSHER_MEDIA_OBSERVER_HPP
#define GB28181PUSHER_MEDIA_OBSERVER_HPP

#include "eXosip2/eX_setup.h"
#include <string>

class MediaObserver {
public:
    virtual ~MediaObserver() = default;

    virtual void onStartPushStream(eXosip_event_t *event) = 0;

    virtual void initAudioReceiver(const std::string &source_id, const std::string &target_id) = 0;

    virtual void onStartReceiveAudio(eXosip_event_t *event) = 0;

    virtual void onMediaClosed(int cid) = 0;
};


#endif //GB28181PUSHER_MEDIA_OBSERVER_HPP
