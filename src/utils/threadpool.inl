#include "threadpool.h"


template<typename T>
ThreadPool<T>::ThreadPool(int threadcount, int chunksize) :
    m_chunksize(chunksize),
#ifdef __EMSCRIPTEN__
    m_workers(),
#else
    m_workers(threadcount),
#endif
    m_tasks(nullptr),
    m_exit(false),
    m_startWorkers(),
    m_stoppedWorkers(),
    m_mutex(),
    m_currentIndex(),
    m_endIndex()
{
#ifdef __EMSCRIPTEN__
    (void)threadcount;
#endif
    m_startWorkers = 0;
    m_stoppedWorkers = m_workers.size();
#ifndef __EMSCRIPTEN__
    for (int i = 0; i < m_workers.size(); i++) {
        m_workers[i] = std::thread(&ThreadPool<T>::worker, this);
    }
#endif
}

template<typename T>
ThreadPool<T>::~ThreadPool() {
#ifndef __EMSCRIPTEN__
    {
        std::lock_guard<std::mutex> guard(m_mutex);
        m_exit = true;
    }
    startWorkers();
    for (std::thread& thread : m_workers) {
        thread.join();
    }
#endif
}

template<typename T>
void ThreadPool<T>::map(std::function<void(T&)> function, std::vector<T>& data) {
    map(function, data, 0, data.size());
}

template<typename T>
void ThreadPool<T>::map(std::function<void(T&)> function, std::vector<T>& data, int start, int end) {
    if (end - start == 0) {
        return;
    }
#ifdef __EMSCRIPTEN__
    for (int i = start; i < end; i++) {
        function(data[i % data.size()]);
    }
#else
    {
        std::lock_guard<std::mutex> guard(m_mutex);
        m_function = function;
        m_tasks = &data;
        m_currentIndex = start;
        m_endIndex = end;
    }

    startWorkers();

    // The predicate matters: the workers can finish before this thread starts to wait.
    std::unique_lock<std::mutex> lock(m_mutex);
    m_stopSignal.wait(lock, [&] { return m_stoppedWorkers == static_cast<int>(m_workers.size()); });
#endif
}

template<typename T>
void ThreadPool<T>::startWorkers() {
    {
        // Changed under the workers' mutex so a worker cannot miss the signal between its check and its wait.
        std::lock_guard<std::mutex> guard(m_mutex);
        m_stoppedWorkers = 0;
        m_startWorkers = static_cast<int>(m_workers.size());
    }
    m_startSignal.notify_all();
}

template<typename T>
void ThreadPool<T>::worker() {
    while (true) {
        std::unique_lock<std::mutex> lock(m_mutex);
        m_startSignal.wait(lock, [&] { return m_startWorkers > 0; });
        if (m_exit) {
            return;
        }
        m_startWorkers--;
        lock.unlock();
        
        //std::cout << "work" << std::this_thread::get_id() << std::endl;
        //std::this_thread::sleep_for(std::chrono::seconds(1));

        int task;
        while ((task = getTask()) >= 0) {
            int end = std::min(task + m_chunksize, m_endIndex);
            for (int i = task; i < end; i++) {
                m_function((*m_tasks)[i % m_tasks->size()]);
            }
        }

        lock.lock();
        if (++m_stoppedWorkers == static_cast<int>(m_workers.size())) {
            m_stopSignal.notify_all();
        }
    }
}

template<typename T>
int ThreadPool<T>::getTask() {
    // get current value and increment by chunksize
    int index = m_currentIndex.fetch_add(m_chunksize);

    if (index >= m_endIndex) {
        return -1;
    }
    return index;
}
