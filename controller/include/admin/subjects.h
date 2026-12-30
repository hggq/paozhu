
#pragma once
#include <chrono>
#include <thread>
#include "httppeer.h"

namespace http
{        
	std::string admin_subjects(std::shared_ptr<httppeer> peer);
	std::string admin_subjectedit(std::shared_ptr<httppeer> peer);
	std::string admin_subjectpost(std::shared_ptr<httppeer> peer);
	std::string admin_subjectraw(std::shared_ptr<httppeer> peer);
	std::string admin_subjectrawpost(std::shared_ptr<httppeer> peer);
	std::string admin_llmstxt(std::shared_ptr<httppeer> peer);
	std::string admin_llmstxtpost(std::shared_ptr<httppeer> peer);
	std::string admin_subjectdelete(std::shared_ptr<httppeer> peer);
}
