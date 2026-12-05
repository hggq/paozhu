#ifndef __HTTP_PZ_CACHE_H
#define __HTTP_PZ_CACHE_H

#if defined(_MSC_VER) && (_MSC_VER >= 1200)
#pragma once
#endif// defined(_MSC_VER) && (_MSC_VER >= 1200)
#include <string>
#include <map>
#include <mutex>

namespace http
{
template <typename BASETYPE_T>
std::map<std::string, BASETYPE_T> &get_pz_cache()
{
    // 周期清理线程可能在 main 返回后再醒一次；容器故意不析构，
    // 以免它在静态析构之后访问已销毁的容器（orm 缓存同处置）
    static std::map<std::string, BASETYPE_T> *instance = new std::map<std::string, BASETYPE_T>();
    return *instance;
}

template <typename BASE_TYPE>
class pzcache
{
  private:
    pzcache(){};
    ~pzcache(){};
    pzcache(const pzcache &);
    pzcache &operator=(const pzcache &);

  public:
    struct data_cache_t
    {
        BASE_TYPE data;
        unsigned int exptime = 0;
    };

  public:
    void save(const std::string &hashid, const BASE_TYPE &data_list, int expnum = 0, bool cover_data = false)
    {
        std::map<std::string, data_cache_t> &obj = get_pz_cache<data_cache_t>();
        struct data_cache_t temp;
        temp.data = data_list;
        if (expnum != 0)
        {
            temp.exptime = http::timeid() + expnum;
        }
        else
        {
            temp.exptime = 0;
        }
        std::unique_lock<std::mutex> lock(editlock);
        auto [_, success] = obj.insert({hashid, temp});
        if (!success)
        {
            if (cover_data)
            {
                obj[hashid] = temp;
            }
            else
            {
                obj[hashid].exptime = temp.exptime;
            }
        }
    }
    void save(const std::string &hashid, BASE_TYPE &&data_list, int expnum = 0, bool cover_data = false)
    {
        std::map<std::string, data_cache_t> &obj = get_pz_cache<data_cache_t>();
        struct data_cache_t temp;
        temp.data = std::move(data_list);
        if (expnum != 0)
        {
            temp.exptime = http::timeid() + expnum;
        }
        else
        {
            temp.exptime = 0;
        }
        std::unique_lock<std::mutex> lock(editlock);
        auto iter = obj.find(hashid);
        if (iter == obj.end())
        {
            obj.emplace(hashid, std::move(temp));
        }
        else if (cover_data)
        {
            iter->second = std::move(temp);
        }
        else
        {
            iter->second.exptime = temp.exptime;
        }
    }

    bool remove(const std::string &hashid)
    {
        std::map<std::string, data_cache_t> &obj = get_pz_cache<data_cache_t>();
        std::unique_lock<std::mutex> lock(editlock);
        auto iter = obj.find(hashid);
        if (iter != obj.end())
        {
            obj.erase(iter++);
            return true;
        }
        return false;
    }
    // 清所有 exptime != 0 且 < nowtime 的键；exptime==0（永久）与未过期项保留。
    // 每个分支都必须推进迭代器，否则持 editlock 死循环 = 全站 session 读写卡死。
    void remove_exptime()
    {
        std::map<std::string, data_cache_t> &obj = get_pz_cache<data_cache_t>();
        unsigned int nowtime                     = http::timeid();
        std::unique_lock<std::mutex> lock(editlock);
        for (auto iter = obj.begin(); iter != obj.end();)
        {
            if (iter->second.exptime != 0 && iter->second.exptime < nowtime)
            {
                iter = obj.erase(iter);
            }
            else
            {
                ++iter;
            }
        }
    }
    void clear()
    {
        std::map<std::string, data_cache_t> &obj = get_pz_cache<data_cache_t>();
        std::unique_lock<std::mutex> lock(editlock);
        obj.clear();
    }
    int check(const std::string &hashid)
    {
        std::map<std::string, data_cache_t> &obj = get_pz_cache<data_cache_t>();
        unsigned int nowtime                     = http::timeid();
        std::unique_lock<std::mutex> lock(editlock);
        auto iter = obj.find(hashid);
        if (iter != obj.end())
        {
            if (iter->second.exptime == 0)
            {
                return 0;
            }
            int temp = (int)(iter->second.exptime - nowtime);
            if (temp == -1)
            {
                return -2;
            }
            return temp;
        }
        return -1;
    }

    int update(const std::string &hashid, int exptime = 0)
    {
        std::map<std::string, data_cache_t> &obj = get_pz_cache<data_cache_t>();
        unsigned int nowtime                     = http::timeid() + exptime;
        if (exptime == 0)
        {
            nowtime = 0;
        }
        std::unique_lock<std::mutex> lock(editlock);
        auto iter = obj.find(hashid);
        if (iter != obj.end())
        {
            if (iter->second.exptime == 0)
            {
                iter->second.exptime = nowtime;
                return 0;
            }
            iter->second.exptime = nowtime;
            return 1;
        }
        return -1;
    }

    // 返回值语义：拷贝在锁内完成，避免锁释放后到调用方拷贝之间出现
    // 并发 save(cover_data=true) 导致的数据竞态，或 remove() / remove_exptime()
    // 导致的 use-after-free。所有现有调用点都是按值接收（auto x = cache.get(...)），
    // 改成返回值零破坏，只是把本来就要发生的一次拷贝提前到锁内。
    // Value return: copy happens under lock, eliminating the window where
    // another thread could remove / overwrite the entry between unlock and
    // caller-side copy. All call sites already receive by value (auto x = ...),
    // so this change is ABI-safe with zero breakage.
    BASE_TYPE get(const std::string &hashid)
    {
        std::map<std::string, data_cache_t> &obj = get_pz_cache<data_cache_t>();
        unsigned int nowtime                     = http::timeid();
        std::unique_lock<std::mutex> lock(editlock);
        auto iter = obj.find(hashid);
        if (iter != obj.end())
        {
            if (iter->second.exptime == 0)
            {
                return iter->second.data;
            }

            if (iter->second.exptime >= nowtime)
            {
                return iter->second.data;
            }
            else
            {
                obj.erase(iter++);
            }
        }
        throw "Not in pzcache";
    }
    static pzcache &conn()
    {
        // 单例不析构：清理线程拿着本对象的 this，静态析构后它可能再醒一次
        static pzcache *instance = new pzcache();
        return *instance;
    }

  public:
    std::mutex editlock;
};
}// namespace http
#endif