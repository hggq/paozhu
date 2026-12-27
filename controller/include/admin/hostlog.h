
#pragma once
#include <chrono>
#include <thread>
#include "httppeer.h"

namespace http
{        
	std::string admin_hostlog(std::shared_ptr<httppeer> peer);
	std::string admin_hostlogclearall(std::shared_ptr<httppeer> peer);
	std::string admin_hostlogclearbefore(std::shared_ptr<httppeer> peer);
	std::string admin_hostlogstats(std::shared_ptr<httppeer> peer);
}
