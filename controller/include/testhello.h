
#pragma once
#include <chrono>
#include <thread>
#include "httppeer.h"

namespace http
{        
	asio::awaitable<std::string> testhello(std::shared_ptr<httppeer> peer);
	std::string testhellobusy(std::shared_ptr<httppeer> peer);
	asio::awaitable<std::string> arena_delay(std::shared_ptr<httppeer> peer);
}
