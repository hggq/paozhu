#include<iostream>
#include <cstdio>
#include <string>
#include <sstream>
#include <map> 
#include <vector>
#include <ctime>
#include <array>
#include <sys/stat.h>
#include <cstdlib>
#include "request.h"
#include "datetime.h"
#include "cookie.h"
#include "urlcode.h"
#include "loadviewso.h"
#include "viewso_param.h"
#include "http_so_common_api.h"
#include "viewsrc.h"
//This file create by paozhu
namespace http {

namespace view {
	namespace admin{
 		 std::string hostlogstats([[maybe_unused]] const struct view_param &vinfo,[[maybe_unused]] http::obj_val &obj)
			{
 
                     std::ostringstream echo;
                     try
                     {
                    
        
 			 echo<<"<!doctype html>\n<html lang=\"zh-CN\" data-bs-theme=\"auto\">\n\n<head>\n  <meta charset=\"utf-8\">\n  <meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n  <title>搜索来源分析</title>\n\n  <link href=\"/assets/dist/css/bootstrap.min.css\" rel=\"stylesheet\">\n  <link rel=\"stylesheet\" href=\"/assets/icons/font/bootstrap-icons.css\">\n  <link href=\"/css/dashboard.css\" rel=\"stylesheet\">\n  <script src=\"/js/jquery.min.js\"></script>\n</head>\n\n<body>\n\n  <div class=\"container-fluid\">\n\n    <h5 class=\"card-title mt-2\">搜索来源分析</h5>\n    <hr>\n\n    <div class=\"row p-3\">\n      <div class=\"col-10\">\n        <div class=\"btn-group\" role=\"group\" aria-label=\"天数选择\">\n          ";
 auto cur_days = obj["days"].to_int(); 
 			 echo<<"          ";
 for(int d : {1,3,7,15,30}){ 
 			 echo<<"            <a class=\"btn ";
 if(cur_days==d){ 
 			 echo<<"btn-primary";
 }else{ 
 			 echo<<"btn-outline-secondary";
 } 
 			 echo<<"\"\n               href=\"/admin/hostlogstats?days=";
 echo<<std::to_string(d); 
 			 echo<<"\">\n              ";
 echo<<std::to_string(d); 
 			 echo<<"天\n            </a>\n          ";
 } 
 			 echo<<"        </div>\n        <span class=\"ms-3 text-muted\">统计近 ";
 echo<<std::to_string(cur_days); 
 			 echo<<" 天内搜索引擎来站的关键词词频</span>\n      </div>\n    </div>\n\n    <div class=\"row p-3\">\n      <div class=\"col-10\">\n        <table class=\"table table-bordered table-sm\">\n          <thead>\n            <tr>\n              <th scope=\"col\">#</th>\n              <th scope=\"col\">关键词</th>\n              <th scope=\"col\">次数</th>\n            </tr>\n          </thead>\n          <tbody>\n            ";
 unsigned int idx = 0; 
 			 echo<<"            ";
 for(auto &a:obj["alist"].as_array()){ 
 			 echo<<"            <tr>\n              <td>";
 idx++; echo<<std::to_string(idx); 
 			 echo<<"</td>\n              <td>";
 echo<<a["keywords"].to_string(); 
 			 echo<<"</td>\n              <td>";
 echo<<a["freq"].to_string(); 
 			 echo<<"</td>\n            </tr>\n            ";
 } 
 			 echo<<"            ";
 if(idx==0){ 
 			 echo<<"            <tr><td colspan=\"3\" class=\"text-center text-muted\">近 ";
 echo<<std::to_string(cur_days); 
 			 echo<<" 天暂无搜索引擎来源记录</td></tr>\n            ";
 } 
 			 echo<<"          </tbody>\n        </table>\n      </div>\n    </div>\n\n  </div>\n\n  <script src=\"/assets/dist/js/bootstrap.bundle.min.js\"></script>\n</body>\n\n</html>\n";

                    }
                    catch(const char *e)
                    {
                        echo << e;
                        return echo.str();
                    }
                  return echo.str();
             }

         }
        }
       }
    