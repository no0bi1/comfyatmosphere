// models: a unit's model is told apart from a doodad by what it draws. A draw is a unit's when its vertex
// buffer holds as many vertices as a view of the model the unit wears, so each display's view sizes are read:
// CreatureDisplayInfo.dbc gives the model's row, CreatureModelData.dbc its file, and the .m2 its views.

#define WIN32_LEAN_AND_MEAN

#include <windows.h>

#include "common.h"
#include "models.h"
#include "mpq.h"

#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>

namespace
{
    struct Model { bool done = false; std::vector<uint32_t> views; };

    std::unordered_map<unsigned, Model> g_models;   // render thread only
    std::mutex                          g_mx;       // the two queues
    std::condition_variable             g_cv;
    std::deque<unsigned>                g_jobs;
    std::deque<std::pair<unsigned, std::vector<uint32_t>>> g_done;

    uint32_t U32(const std::vector<uint8_t>& d, size_t at)
    {
        uint32_t v = 0;
        if (at + 4 <= d.size())
            memcpy(&v, &d[at], 4);
        return v;
    }

    // Field `field` of every row of a DBC, by the id in field 0; strings = the field is a string offset.
    template <typename F> void ReadDbc(const char* name, unsigned field, F&& row)
    {
        std::vector<uint8_t> d;
        if (!MpqRead(name, d) || d.size() < 20 || U32(d, 0) != 0x43424457)   // "WDBC"
        {
            Log("models: %s could not be read", name);
            return;
        }
        const uint32_t rows = U32(d, 4), size = U32(d, 12), strSize = U32(d, 16);
        const size_t strs = 20 + static_cast<size_t>(rows) * size;
        if (size < (field + 1) * 4 || strs + strSize > d.size())
            return;
        for (uint32_t r = 0; r < rows; ++r)
        {
            const size_t at = 20 + static_cast<size_t>(r) * size;
            row(U32(d, at), U32(d, at + field * 4), d, strs);
        }
    }

    void Loader()
    {
        const bool open = MpqOpen();
        std::unordered_map<unsigned, unsigned>    displayModel;
        std::unordered_map<unsigned, std::string> modelName;
        if (open)
        {
            ReadDbc("DBFilesClient\\CreatureDisplayInfo.dbc", 1,
                    [&](uint32_t id, uint32_t model, const std::vector<uint8_t>&, size_t) { displayModel[id] = model; });
            ReadDbc("DBFilesClient\\CreatureModelData.dbc", 2,
                    [&](uint32_t id, uint32_t off, const std::vector<uint8_t>& d, size_t strs) {
                        std::string name;
                        for (size_t k = strs + off; k < d.size() && d[k]; ++k)
                            name += static_cast<char>(d[k]);
                        modelName[id] = name;
                    });
        }
        for (;;)
        {
            unsigned display;
            {
                std::unique_lock<std::mutex> lock(g_mx);
                g_cv.wait(lock, [] { return !g_jobs.empty(); });
                display = g_jobs.front();
                g_jobs.pop_front();
            }
            std::vector<uint32_t> views;
            const auto d = displayModel.find(display);
            const auto m = d != displayModel.end() ? modelName.find(d->second) : modelName.end();
            if (m != modelName.end())
            {
                // The DBC says .mdx; the archives hold .m2.
                const std::string name = m->second.substr(0, m->second.find_last_of('.')) + ".m2";
                std::vector<uint8_t> f;
                // The views: their count at 0x4C and offset at 0x50, 44 bytes each, the vertex count first.
                if (MpqRead(name.c_str(), f) && f.size() >= 0x54 && U32(f, 0) == 0x3032444D)   // "MD20"
                {
                    const uint32_t nViews = U32(f, 0x4C), ofs = U32(f, 0x50);
                    for (uint32_t v = 0; v < nViews && v < 8 && ofs + (v + 1) * 44 <= f.size(); ++v)
                        views.push_back(U32(f, ofs + v * 44));
                }
            }
            std::lock_guard<std::mutex> lock(g_mx);
            g_done.push_back({ display, std::move(views) });
        }
    }
}

const std::vector<uint32_t>* CreatureModelViews(unsigned display)
{
    static bool started = false;
    if (!started)
    {
        std::thread(Loader).detach();
        started = true;
    }
    {
        std::lock_guard<std::mutex> lock(g_mx);
        for (auto& r : g_done)
            g_models[r.first] = { true, std::move(r.second) };
        g_done.clear();
        if (!g_models.count(display))
        {
            g_models[display] = Model();
            g_jobs.push_back(display);
            g_cv.notify_one();
        }
    }
    const Model& m = g_models[display];
    return m.done && !m.views.empty() ? &m.views : nullptr;
}
