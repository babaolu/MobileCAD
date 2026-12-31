#pragma once

#include <atomic>
#include <chrono>
#include <exception>
#include <functional>
#include <new>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "geometry/ModelOps.h"
#include "scene/SceneTypes.h"

namespace app
{

// What a slow modelling step made, without GPU buffers
struct JobResult
{
    std::vector<SceneObject> parts;
    std::string error;  // nothing was made, and why
    std::string note;   // what was made
    bool cancelled{false};
    bool ok() const { return error.empty() && !cancelled; }
};

// Runs one slow modelling step on its own thread. The step works on copies and never touches the
// app, so the scene stays as it is until the main thread takes the finished result.
class BackgroundJob
{
   public:
    using Work = std::function<JobResult(const geometry::ops::Context&)>;

    explicit BackgroundJob(Work work)
        : m_start(std::chrono::steady_clock::now()),
          m_thread([this, w = std::move(work)] { run(w); })
    {
    }
    ~BackgroundJob()
    {
        cancel();
        m_thread.join();
    }
    BackgroundJob(const BackgroundJob&) = delete;
    BackgroundJob& operator=(const BackgroundJob&) = delete;

    void cancel() { m_context.Cancel(); }
    bool cancelRequested() const { return m_context.Cancelled(); }
    bool finished() const { return m_finished.load(std::memory_order_acquire); }
    JobResult take() { return std::move(m_result); }  // once finished
    float milliseconds() const
    {
        return std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - m_start)
            .count();
    }

   private:
    void run(const Work& work)
    {
        try
        {
            m_result = work(m_context);
        }
        catch (const std::bad_alloc&)
        {
            m_result = {};
            m_result.error = "There isn't enough memory for this. Use less detail.";
        }
        catch (const std::exception& e)
        {
            m_result = {};
            m_result.error = std::string("This failed: ") + e.what();
        }
        if (m_context.Cancelled())
        {
            m_result = {};
            m_result.cancelled = true;
        }
        m_finished.store(true, std::memory_order_release);
    }

    geometry::ops::Context m_context;
    JobResult m_result;
    std::atomic<bool> m_finished{false};
    std::chrono::steady_clock::time_point m_start;
    std::thread m_thread;  // last: it uses everything above
};

}  // namespace app
