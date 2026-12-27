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
 		 std::string hostlog([[maybe_unused]] const struct view_param &vinfo,[[maybe_unused]] http::obj_val &obj)
			{
 
                     std::ostringstream echo;
                     try
                     {
                    
        
 			 echo<<"<!doctype html>\n<html lang=\"zh-CN\" data-bs-theme=\"auto\">\n\n<head>\n  <meta charset=\"utf-8\">\n  <meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n  <title>后台日志管理</title>\n\n  <link href=\"/assets/dist/css/bootstrap.min.css\" rel=\"stylesheet\">\n  <link rel=\"stylesheet\" href=\"/assets/icons/font/bootstrap-icons.css\">\n  <link href=\"/css/dashboard.css\" rel=\"stylesheet\">\n  <script src=\"/js/jquery.min.js\"></script>\n</head>\n\n<body>\n\n  <div class=\"container-fluid\">\n\n    <h5 class=\"card-title mt-2\">后台日志管理</h5>\n    <hr>\n\n    <div class=\"row p-3\">\n      <div class=\"col-10\">\n        <form class=\"row g-2\" method=\"post\" action=\"/admin/hostlogclearbefore\">\n          <div class=\"col-auto\">\n            <input type=\"date\" class=\"form-control\" name=\"before_date\" required>\n          </div>\n          <div class=\"col-auto\">\n            <button type=\"submit\" class=\"btn btn-outline-warning\" onclick=\"return confirm('确定清除该日期之前的所有日志？')\">清除该日期之前</button>\n          </div>\n          <div class=\"col-auto\">\n            <a class=\"btn btn-outline-primary\" href=\"/admin/hostlogstats\">搜索来源分析</a>\n          </div>\n          <div class=\"col-auto\">\n            <a class=\"btn btn-outline-danger\" href=\"/admin/hostlogclearall\"\n               onclick=\"return confirm('确定清空全部日志？此操作不可恢复！')\">清空全部</a>\n          </div>\n        </form>\n      </div>\n    </div>\n\n    <div class=\"row p-3\">\n      <div class=\"col-10\">\n        <table class=\"table table-bordered table-sm\">\n          <thead>\n            <tr>\n              <th scope=\"col\">ID</th>\n              <th scope=\"col\">IP</th>\n              <th scope=\"col\">Host</th>\n              <th scope=\"col\">URL</th>\n              <th scope=\"col\">Referer</th>\n              <th scope=\"col\">关键词</th>\n              <th scope=\"col\">搜索来源</th>\n              <th scope=\"col\">User-Agent</th>\n              <th scope=\"col\">访问时间</th>\n            </tr>\n          </thead>\n          <tbody>\n            ";
 for(auto &a:obj["alist"].as_array()){ 
 			 echo<<"            <tr>\n              <td>";
 echo<<a["logid"].to_string(); 
 			 echo<<"</td>\n              <td>";
 echo<<a["ip"].to_string(); 
 			 echo<<"</td>\n              <td>";
 echo<<a["hostname"].to_string(); 
 			 echo<<"</td>\n              <td>";
 echo<<a["cururl"].to_string(); 
 			 echo<<"</td>\n              <td>";
 echo<<a["referer"].to_string(); 
 			 echo<<"</td>\n              <td>";
 echo<<a["keywords"].to_string(); 
 			 echo<<"</td>\n              <td>";
 echo<<a["hostsource"].to_string(); 
 			 echo<<"</td>\n              <td style=\"max-width:260px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;\" title=\"";
 echo<<a["useragent"].to_string(); 
 			 echo<<"\">";
 echo<<a["useragent"].to_string(); 
 			 echo<<"</td>\n              <td>";
 echo<<a["visittime"].to_string(); 
 			 echo<<"</td>\n            </tr>\n            ";
 } 
 			 echo<<"          </tbody>\n        </table>\n      </div>\n    </div>\n\n    <div class=\"row p-3\">\n      <div class=\"col-10\">\n        <nav aria-label=\"Page navigation\">\n          <ul class=\"pagination\">\n          ";
 if(obj["pageinfo"]["min"].to_int()>1){ 
 			 echo<<"            <li class=\"page-item\"><a class=\"page-link\" href=\"/admin/hostlog?page=";
echo<<obj["pageinfo"]["current"].to_int(); 
 			 echo<<"\">1</a></li>\n          ";
 } 
 			 echo<<"          ";
 if(obj["pageinfo"]["current"].to_int()>1){ 
 			 echo<<"            <li class=\"page-item\"><a class=\"page-link\" href=\"/admin/hostlog?page=";
echo<<(obj["pageinfo"]["current"].to_int()-1); 
 			 echo<<"\">上一页</a></li>\n          ";
 } 
 			 echo<<"            ";
 unsigned int maxpage=obj["pageinfo"]["max"].to_int(); 
 			 echo<<"            ";
 unsigned int currentpage=obj["pageinfo"]["current"].to_int(); 
 			 echo<<"            ";
 for(unsigned int i=obj["pageinfo"]["min"].to_int();i<=maxpage;i++){ 
 			 echo<<"            ";
 if(i==currentpage){ 
 			 echo<<"            <li class=\"page-item\"><a class=\"page-link active\" href=\"/admin/hostlog?page=";
echo<<std::to_string(i); 
 			 echo<<"\">";
 echo<<std::to_string(i); 
 			 echo<<"</a></li>\n            ";
 }else{ 
 			 echo<<"            <li class=\"page-item\"><a class=\"page-link\" href=\"/admin/hostlog?page=";
echo<<std::to_string(i); 
 			 echo<<"\">";
 echo<<std::to_string(i); 
 			 echo<<"</a></li>\n            ";
 } 
 			 echo<<"            ";
 } 
 			 echo<<"            ";
 if(obj["pageinfo"]["current"].to_int()<obj["pageinfo"]["total"].to_int()){ 
 			 echo<<"            <li class=\"page-item\"><a class=\"page-link\" href=\"/admin/hostlog?page=";
echo<<(obj["pageinfo"]["current"].to_int()+1); 
 			 echo<<"\">下一页</a></li>\n            ";
 } 
 			 echo<<"            ";
 if(obj["pageinfo"]["total"].to_int()>obj["pageinfo"]["max"].to_int()){ 
 			 echo<<"            <li class=\"page-item\"><a class=\"page-link\" href=\"/admin/hostlog?page=";
echo<<obj["pageinfo"]["total"].to_int(); 
 			 echo<<"\">";
echo<<obj["pageinfo"]["total"].to_string(); 
 			 echo<<"</a></li>\n            ";
 } 
 			 echo<<"          </ul>\n        </nav>\n      </div>\n    </div>\n\n  </div>\n\n  <script src=\"/assets/dist/js/bootstrap.bundle.min.js\"></script>\n</body>\n\n</html>\n";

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
    