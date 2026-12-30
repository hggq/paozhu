
#pragma once
#include <chrono>
#include <thread>
#include "httppeer.h"

namespace http
{        
	std::string admin_sitemap(std::shared_ptr<httppeer> peer);
	std::string admin_sitemapcreate(std::shared_ptr<httppeer> peer);
}
