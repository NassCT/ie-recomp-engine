#include "ntr/online_social.h"

#include <atomic>
#include <thread>
#include <utility>

namespace ntr::online {

struct SocialLink::Job {
    std::atomic<bool> ready{false};
    LauncherAnswer answer;
};

void SocialLink::configure(std::string url, std::string key) {
    const bool usable = !url.empty() && !key.empty();
    url_ = usable ? std::move(url) : std::string();
    key_ = usable ? std::move(key) : std::string();
    state_ = {};
    known_ = false;
    next_read_ms_ = 0;
    job_.reset();
    asking_.reset();
    queue_.clear();
    done_.clear();
}

void SocialLink::ask(SocialAsk what) {
    if (on()) queue_.push_back(std::move(what));
}

void SocialLink::start(std::string body) {
    job_ = std::make_shared<Job>();
    // Detached, with its own share of the answer: quitting the game never waits for it.
    std::thread([job = job_, url = url_, key = key_, body = std::move(body)] {
        job->answer = launcher_request(url, key, body, 12000);
        job->ready.store(true, std::memory_order_release);
    }).detach();
}

void SocialLink::tick(uint64_t now_ms) {
    if (!on()) return;
    if (job_) {
        if (!job_->ready.load(std::memory_order_acquire)) return;
        const std::shared_ptr<Job> job = std::move(job_);
        job_.reset();
        if (asking_) {
            const bool ok = job->answer.status == 200;
            done_.push_back({std::move(*asking_), ok, ok ? std::string() : social_error_code(job->answer.body)});
            asking_.reset();
            next_read_ms_ = 0;  // what the action changed
        } else if (SocialState st; job->answer.status == 200 && parse_social_state(job->answer.body, st)) {
            state_ = std::move(st);
            known_ = true;
        }
    }
    if (!queue_.empty()) {
        asking_ = std::move(queue_.front());
        queue_.pop_front();
        start(social_ask_json(*asking_));
    } else if (now_ms >= next_read_ms_) {
        next_read_ms_ = now_ms + kPollMs;
        start({});
    }
}

std::vector<SocialDone> SocialLink::take_done() { return std::exchange(done_, {}); }

}  // namespace ntr::online
