#ifndef ORM_CMS_SITELOGBASEMATA_H
#define ORM_CMS_SITELOGBASEMATA_H
/*
*This file is auto create from paozhu_cli
*本文件为自动生成 Sat, 26 Dec 2026 04:01:22 GMT
***/
#include <iostream>
#include <charconv>
#include <cstdio>
#include <sstream>
#include <array>
#include <map>
#include <string_view>
#include <string>
#include <cstring>
#include <vector>
#include <set>
#include <ctime>
#include <array>
#include <concepts>
#include <utility>
#include <bit>
#include <algorithm>
#include <bitset>
#include "unicode.h"

namespace orm { 
   
     namespace cms { 

namespace sitelog_info
{
 
    static constexpr std::size_t col_count = 17;
    enum class cols : unsigned char 
    {
		logid = 0,
		userid = 1,
		memberid = 2,
		ipport = 3,
		httpv = 4,
		seqnum = 5,
		ipaddress = 6,
		visittime = 7,
		dateid = 8,
		useragent = 9,
		referer = 10,
		cururl = 11,
		keywords = 12,
		hostname = 13,
		hostsource = 14,
		derefererurl = 15,
		deurl = 16,

    };

    struct meta
    {
		 unsigned  int  logid = 0; ///**/
		 unsigned  int  userid = 0; ///**/
		 unsigned  int  memberid = 0; ///**/
		 unsigned  int  ipport = 0; ///**/
		 unsigned  char  httpv = 0; ///*https http2*/
		 unsigned  int  seqnum = 0; ///**/
		 std::string  ipaddress = ""; ///**/
		 unsigned  int  visittime = 0; ///**/
		 unsigned  int  dateid = 0; ///**/
		 std::string  useragent = ""; ///**/
		 std::string  referer = ""; ///**/
		 std::string  cururl = ""; ///**/
		 std::string  keywords = ""; ///**/
		 std::string  hostname = ""; ///**/
		 std::string  hostsource = ""; ///**/
		 std::string  derefererurl = ""; ///**/
		 std::string  deurl = ""; ///**/
	};
  
    struct meta_tree
    {
		 unsigned  int  logid = 0; ///**/
		 unsigned  int  userid = 0; ///**/
		 unsigned  int  memberid = 0; ///**/
		 unsigned  int  ipport = 0; ///**/
		 unsigned  char  httpv = 0; ///*https http2*/
		 unsigned  int  seqnum = 0; ///**/
		 std::string  ipaddress = ""; ///**/
		 unsigned  int  visittime = 0; ///**/
		 unsigned  int  dateid = 0; ///**/
		 std::string  useragent = ""; ///**/
		 std::string  referer = ""; ///**/
		 std::string  cururl = ""; ///**/
		 std::string  keywords = ""; ///**/
		 std::string  hostname = ""; ///**/
		 std::string  hostsource = ""; ///**/
		 std::string  derefererurl = ""; ///**/
		 std::string  deurl = ""; ///**/

	 std::vector<meta_tree> children;
 };
  
    struct meta_tree_ptr
    {
		 unsigned  int  logid = 0; ///**/
		 unsigned  int  userid = 0; ///**/
		 unsigned  int  memberid = 0; ///**/
		 unsigned  int  ipport = 0; ///**/
		 unsigned  char  httpv = 0; ///*https http2*/
		 unsigned  int  seqnum = 0; ///**/
		 std::string  ipaddress = ""; ///**/
		 unsigned  int  visittime = 0; ///**/
		 unsigned  int  dateid = 0; ///**/
		 std::string  useragent = ""; ///**/
		 std::string  referer = ""; ///**/
		 std::string  cururl = ""; ///**/
		 std::string  keywords = ""; ///**/
		 std::string  hostname = ""; ///**/
		 std::string  hostsource = ""; ///**/
		 std::string  derefererurl = ""; ///**/
		 std::string  deurl = ""; ///**/

	 std::vector<std::unique_ptr<meta_tree>> children;
 };
 
    template<cols Col>
    auto getField(const meta& m) 
    {
    	if constexpr (Col == cols::logid) { 
		 return m.logid;
		} else if constexpr (Col == cols::userid) { 
		 return m.userid;
		} else if constexpr (Col == cols::memberid) { 
		 return m.memberid;
		} else if constexpr (Col == cols::ipport) { 
		 return m.ipport;
		} else if constexpr (Col == cols::httpv) { 
		 return m.httpv;
		} else if constexpr (Col == cols::seqnum) { 
		 return m.seqnum;
		} else if constexpr (Col == cols::ipaddress) { 
		 return m.ipaddress;
		} else if constexpr (Col == cols::visittime) { 
		 return m.visittime;
		} else if constexpr (Col == cols::dateid) { 
		 return m.dateid;
		} else if constexpr (Col == cols::useragent) { 
		 return m.useragent;
		} else if constexpr (Col == cols::referer) { 
		 return m.referer;
		} else if constexpr (Col == cols::cururl) { 
		 return m.cururl;
		} else if constexpr (Col == cols::keywords) { 
		 return m.keywords;
		} else if constexpr (Col == cols::hostname) { 
		 return m.hostname;
		} else if constexpr (Col == cols::hostsource) { 
		 return m.hostsource;
		} else if constexpr (Col == cols::derefererurl) { 
		 return m.derefererurl;
		} else if constexpr (Col == cols::deurl) { 
		 return m.deurl;
		
        } else {
            //static_assert(false, "Unsupported column type");
        }
    }
    
    namespace type {
		using logid =  unsigned  int ;
		using userid =  unsigned  int ;
		using memberid =  unsigned  int ;
		using ipport =  unsigned  int ;
		using httpv =  unsigned  char ;
		using seqnum =  unsigned  int ;
		using ipaddress =  std::string ;
		using visittime =  unsigned  int ;
		using dateid =  unsigned  int ;
		using useragent =  std::string ;
		using referer =  std::string ;
		using cururl =  std::string ;
		using keywords =  std::string ;
		using hostname =  std::string ;
		using hostsource =  std::string ;
		using derefererurl =  std::string ;
		using deurl =  std::string ;

    }

    
    #define ORM_CMS_SITELOG_EXPAND(x) x 
    
    #define ORM_CMS_SITELOG_META_FIELD_TYPE(col) \
         orm::cms::sitelog_info::type::col 
    
    #define ORM_CMS_SITELOG_PROJ_MEMBER(col) \
          ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_META_FIELD_TYPE(col)) col{};
                 
    #define ORM_CMS_SITELOG_PROJ_MEMBERS_1(c1) \
        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBER(c1)) 
     
    #define ORM_CMS_SITELOG_PROJ_MEMBERS_2( c1, c2) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBERS_1( c1)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBER(c2))
         
    #define ORM_CMS_SITELOG_PROJ_MEMBERS_3( c1, c2, c3) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBERS_2( c1, c2)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBER(c3))
         
    #define ORM_CMS_SITELOG_PROJ_MEMBERS_4( c1, c2, c3, c4) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBERS_3( c1, c2, c3)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBER(c4))
         
    #define ORM_CMS_SITELOG_PROJ_MEMBERS_5( c1, c2, c3, c4, c5) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBERS_4( c1, c2, c3, c4)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBER(c5))
         
    #define ORM_CMS_SITELOG_PROJ_MEMBERS_6( c1, c2, c3, c4, c5, c6) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBERS_5( c1, c2, c3, c4, c5)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBER(c6))
         
    #define ORM_CMS_SITELOG_PROJ_MEMBERS_7( c1, c2, c3, c4, c5, c6, c7) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBERS_6( c1, c2, c3, c4, c5, c6)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBER(c7))
         
    #define ORM_CMS_SITELOG_PROJ_MEMBERS_8( c1, c2, c3, c4, c5, c6, c7, c8) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBERS_7( c1, c2, c3, c4, c5, c6, c7)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBER(c8))
         
    #define ORM_CMS_SITELOG_PROJ_MEMBERS_9( c1, c2, c3, c4, c5, c6, c7, c8, c9) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBERS_8( c1, c2, c3, c4, c5, c6, c7, c8)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBER(c9))
         
    #define ORM_CMS_SITELOG_PROJ_MEMBERS_10( c1, c2, c3, c4, c5, c6, c7, c8, c9, c10) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBERS_9( c1, c2, c3, c4, c5, c6, c7, c8, c9)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBER(c10))
         
    #define ORM_CMS_SITELOG_PROJ_MEMBERS_11( c1, c2, c3, c4, c5, c6, c7, c8, c9, c10, c11) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBERS_10( c1, c2, c3, c4, c5, c6, c7, c8, c9, c10)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBER(c11))
         
    #define ORM_CMS_SITELOG_PROJ_MEMBERS_12( c1, c2, c3, c4, c5, c6, c7, c8, c9, c10, c11, c12) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBERS_11( c1, c2, c3, c4, c5, c6, c7, c8, c9, c10, c11)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBER(c12))
         
    #define ORM_CMS_SITELOG_PROJ_MEMBERS_13( c1, c2, c3, c4, c5, c6, c7, c8, c9, c10, c11, c12, c13) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBERS_12( c1, c2, c3, c4, c5, c6, c7, c8, c9, c10, c11, c12)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBER(c13))
         
    #define ORM_CMS_SITELOG_PROJ_MEMBERS_14( c1, c2, c3, c4, c5, c6, c7, c8, c9, c10, c11, c12, c13, c14) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBERS_13( c1, c2, c3, c4, c5, c6, c7, c8, c9, c10, c11, c12, c13)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBER(c14))
         
    #define ORM_CMS_SITELOG_PROJ_MEMBERS_15( c1, c2, c3, c4, c5, c6, c7, c8, c9, c10, c11, c12, c13, c14, c15) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBERS_14( c1, c2, c3, c4, c5, c6, c7, c8, c9, c10, c11, c12, c13, c14)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBER(c15))
         
    #define ORM_CMS_SITELOG_PROJ_MEMBERS_16( c1, c2, c3, c4, c5, c6, c7, c8, c9, c10, c11, c12, c13, c14, c15, c16) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBERS_15( c1, c2, c3, c4, c5, c6, c7, c8, c9, c10, c11, c12, c13, c14, c15)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBER(c16))
         
    #define ORM_CMS_SITELOG_GET_MACRO(_1,_2,_3,_4,_5,_6,_7,_8,_9,_10,_11,_12,_13,_14,_15,_16,NAME,...) NAME 
    
     
    #define ORM_CMS_SITELOG_PROJ_MEMBERS(...) \
        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_GET_MACRO(__VA_ARGS__, \
            ORM_CMS_SITELOG_PROJ_MEMBERS_16, \
            ORM_CMS_SITELOG_PROJ_MEMBERS_15, \
            ORM_CMS_SITELOG_PROJ_MEMBERS_14, \
            ORM_CMS_SITELOG_PROJ_MEMBERS_13, \
            ORM_CMS_SITELOG_PROJ_MEMBERS_12, \
            ORM_CMS_SITELOG_PROJ_MEMBERS_11, \
            ORM_CMS_SITELOG_PROJ_MEMBERS_10, \
            ORM_CMS_SITELOG_PROJ_MEMBERS_9, \
            ORM_CMS_SITELOG_PROJ_MEMBERS_8, \
            ORM_CMS_SITELOG_PROJ_MEMBERS_7, \
            ORM_CMS_SITELOG_PROJ_MEMBERS_6, \
            ORM_CMS_SITELOG_PROJ_MEMBERS_5, \
            ORM_CMS_SITELOG_PROJ_MEMBERS_4, \
            ORM_CMS_SITELOG_PROJ_MEMBERS_3, \
            ORM_CMS_SITELOG_PROJ_MEMBERS_2, \
            ORM_CMS_SITELOG_PROJ_MEMBERS_1, \
        )(__VA_ARGS__))

    
    #define ORM_CMS_SITELOG_COUNT(...) \
        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_GET_MACRO(__VA_ARGS__, 16,15,14,13,12,11,10,9,8,7,6,5,4,3,2,1))
    
    
    #define ORM_CMS_SITELOG_TO_JSON_ITEM(c) \
        oss << "\"" #c "\":" << http::to_json_value(c)
    
    #define ORM_CMS_SITELOG_TO_JSON_1(c1) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_ITEM(c1))
        
    #define ORM_CMS_SITELOG_TO_JSON_2(c1,c2) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_1(c1)); \
            oss << ','; \
            ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_ITEM(c2)) 
        
        
    #define ORM_CMS_SITELOG_TO_JSON_3(c1,c2,c3) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_2(c1,c2)); \
            oss << ','; \
            ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_ITEM(c3)) 
        
        
    #define ORM_CMS_SITELOG_TO_JSON_4(c1,c2,c3,c4) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_3(c1,c2,c3)); \
            oss << ','; \
            ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_ITEM(c4)) 
        
        
    #define ORM_CMS_SITELOG_TO_JSON_5(c1,c2,c3,c4,c5) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_4(c1,c2,c3,c4)); \
            oss << ','; \
            ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_ITEM(c5)) 
        
        
    #define ORM_CMS_SITELOG_TO_JSON_6(c1,c2,c3,c4,c5,c6) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_5(c1,c2,c3,c4,c5)); \
            oss << ','; \
            ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_ITEM(c6)) 
        
        
    #define ORM_CMS_SITELOG_TO_JSON_7(c1,c2,c3,c4,c5,c6,c7) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_6(c1,c2,c3,c4,c5,c6)); \
            oss << ','; \
            ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_ITEM(c7)) 
        
        
    #define ORM_CMS_SITELOG_TO_JSON_8(c1,c2,c3,c4,c5,c6,c7,c8) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_7(c1,c2,c3,c4,c5,c6,c7)); \
            oss << ','; \
            ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_ITEM(c8)) 
        
        
    #define ORM_CMS_SITELOG_TO_JSON_9(c1,c2,c3,c4,c5,c6,c7,c8,c9) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_8(c1,c2,c3,c4,c5,c6,c7,c8)); \
            oss << ','; \
            ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_ITEM(c9)) 
        
        
    #define ORM_CMS_SITELOG_TO_JSON_10(c1,c2,c3,c4,c5,c6,c7,c8,c9,c10) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_9(c1,c2,c3,c4,c5,c6,c7,c8,c9)); \
            oss << ','; \
            ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_ITEM(c10)) 
        
        
    #define ORM_CMS_SITELOG_TO_JSON_11(c1,c2,c3,c4,c5,c6,c7,c8,c9,c10,c11) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_10(c1,c2,c3,c4,c5,c6,c7,c8,c9,c10)); \
            oss << ','; \
            ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_ITEM(c11)) 
        
        
    #define ORM_CMS_SITELOG_TO_JSON_12(c1,c2,c3,c4,c5,c6,c7,c8,c9,c10,c11,c12) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_11(c1,c2,c3,c4,c5,c6,c7,c8,c9,c10,c11)); \
            oss << ','; \
            ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_ITEM(c12)) 
        
        
    #define ORM_CMS_SITELOG_TO_JSON_13(c1,c2,c3,c4,c5,c6,c7,c8,c9,c10,c11,c12,c13) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_12(c1,c2,c3,c4,c5,c6,c7,c8,c9,c10,c11,c12)); \
            oss << ','; \
            ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_ITEM(c13)) 
        
        
    #define ORM_CMS_SITELOG_TO_JSON_14(c1,c2,c3,c4,c5,c6,c7,c8,c9,c10,c11,c12,c13,c14) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_13(c1,c2,c3,c4,c5,c6,c7,c8,c9,c10,c11,c12,c13)); \
            oss << ','; \
            ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_ITEM(c14)) 
        
        
    #define ORM_CMS_SITELOG_TO_JSON_15(c1,c2,c3,c4,c5,c6,c7,c8,c9,c10,c11,c12,c13,c14,c15) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_14(c1,c2,c3,c4,c5,c6,c7,c8,c9,c10,c11,c12,c13,c14)); \
            oss << ','; \
            ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_ITEM(c15)) 
        
        
    #define ORM_CMS_SITELOG_TO_JSON_16(c1,c2,c3,c4,c5,c6,c7,c8,c9,c10,c11,c12,c13,c14,c15,c16) \
         ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_15(c1,c2,c3,c4,c5,c6,c7,c8,c9,c10,c11,c12,c13,c14,c15)); \
            oss << ','; \
            ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_ITEM(c16)) 
        
        
    #define ORM_CMS_SITELOG_TO_JSON_BODY(...) \
        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_GET_MACRO(__VA_ARGS__, \
            ORM_CMS_SITELOG_TO_JSON_16,ORM_CMS_SITELOG_TO_JSON_15,ORM_CMS_SITELOG_TO_JSON_14,ORM_CMS_SITELOG_TO_JSON_13,ORM_CMS_SITELOG_TO_JSON_12,ORM_CMS_SITELOG_TO_JSON_11,ORM_CMS_SITELOG_TO_JSON_10,ORM_CMS_SITELOG_TO_JSON_9,ORM_CMS_SITELOG_TO_JSON_8,ORM_CMS_SITELOG_TO_JSON_7,ORM_CMS_SITELOG_TO_JSON_6,ORM_CMS_SITELOG_TO_JSON_5,ORM_CMS_SITELOG_TO_JSON_4,ORM_CMS_SITELOG_TO_JSON_3,ORM_CMS_SITELOG_TO_JSON_2,ORM_CMS_SITELOG_TO_JSON_1 \
         )(__VA_ARGS__))
         
          
    #define ORM_CMS_SITELOG_UNWRAP(...) __VA_ARGS__  

    #define ORM_CMS_SITELOG_TO_JSON_CUSTOM_ITEM(name) \
        oss << ",\"" #name "\":" << http::to_json_value(name);

    #define ORM_CMS_SITELOG_TO_JSON_CUSTOM_1(n1)  ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_ITEM(n1)) 

#define ORM_CMS_SITELOG_TO_JSON_CUSTOM_2(n1,n2)  ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_1(n1)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_ITEM(n2)) 

#define ORM_CMS_SITELOG_TO_JSON_CUSTOM_3(n1,n2,n3)  ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_2(n1,n2)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_ITEM(n3)) 

#define ORM_CMS_SITELOG_TO_JSON_CUSTOM_4(n1,n2,n3,n4)  ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_3(n1,n2,n3)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_ITEM(n4)) 

#define ORM_CMS_SITELOG_TO_JSON_CUSTOM_5(n1,n2,n3,n4,n5)  ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_4(n1,n2,n3,n4)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_ITEM(n5)) 

#define ORM_CMS_SITELOG_TO_JSON_CUSTOM_6(n1,n2,n3,n4,n5,n6)  ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_5(n1,n2,n3,n4,n5)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_ITEM(n6)) 

#define ORM_CMS_SITELOG_TO_JSON_CUSTOM_7(n1,n2,n3,n4,n5,n6,n7)  ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_6(n1,n2,n3,n4,n5,n6)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_ITEM(n7)) 

#define ORM_CMS_SITELOG_TO_JSON_CUSTOM_8(n1,n2,n3,n4,n5,n6,n7,n8)  ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_7(n1,n2,n3,n4,n5,n6,n7)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_ITEM(n8)) 

#define ORM_CMS_SITELOG_TO_JSON_CUSTOM_9(n1,n2,n3,n4,n5,n6,n7,n8,n9)  ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_8(n1,n2,n3,n4,n5,n6,n7,n8)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_ITEM(n9)) 

#define ORM_CMS_SITELOG_TO_JSON_CUSTOM_10(n1,n2,n3,n4,n5,n6,n7,n8,n9,n10)  ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_9(n1,n2,n3,n4,n5,n6,n7,n8,n9)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_ITEM(n10)) 

#define ORM_CMS_SITELOG_TO_JSON_CUSTOM_11(n1,n2,n3,n4,n5,n6,n7,n8,n9,n10,n11)  ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_10(n1,n2,n3,n4,n5,n6,n7,n8,n9,n10)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_ITEM(n11)) 

#define ORM_CMS_SITELOG_TO_JSON_CUSTOM_12(n1,n2,n3,n4,n5,n6,n7,n8,n9,n10,n11,n12)  ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_11(n1,n2,n3,n4,n5,n6,n7,n8,n9,n10,n11)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_ITEM(n12)) 

#define ORM_CMS_SITELOG_TO_JSON_CUSTOM_13(n1,n2,n3,n4,n5,n6,n7,n8,n9,n10,n11,n12,n13)  ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_12(n1,n2,n3,n4,n5,n6,n7,n8,n9,n10,n11,n12)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_ITEM(n13)) 

#define ORM_CMS_SITELOG_TO_JSON_CUSTOM_14(n1,n2,n3,n4,n5,n6,n7,n8,n9,n10,n11,n12,n13,n14)  ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_13(n1,n2,n3,n4,n5,n6,n7,n8,n9,n10,n11,n12,n13)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_ITEM(n14)) 

#define ORM_CMS_SITELOG_TO_JSON_CUSTOM_15(n1,n2,n3,n4,n5,n6,n7,n8,n9,n10,n11,n12,n13,n14,n15)  ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_14(n1,n2,n3,n4,n5,n6,n7,n8,n9,n10,n11,n12,n13,n14)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_ITEM(n15)) 

#define ORM_CMS_SITELOG_TO_JSON_CUSTOM_16(n1,n2,n3,n4,n5,n6,n7,n8,n9,n10,n11,n12,n13,n14,n15,n16)  ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_15(n1,n2,n3,n4,n5,n6,n7,n8,n9,n10,n11,n12,n13,n14,n15)) ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_ITEM(n16)) 


    #define ORM_CMS_SITELOG_CAT(a, b) ORM_CMS_SITELOG_CAT_(a, b)
    #define ORM_CMS_SITELOG_CAT_(a, b) a##b

    #define ORM_CMS_SITELOG_TO_JSON_CUSTOM_N(_1,_2,_3,_4,_5,_6,_7,_8,_9,_10,_11,_12,_13,_14,_15,_16, N, ...) \
        ORM_CMS_SITELOG_CAT(ORM_CMS_SITELOG_TO_JSON_CUSTOM_, N)

    

    #define ORM_CMS_SITELOG_TO_JSON_CUSTOM(...) \
        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM_N(__VA_ARGS__, 16,15,14,13,12,11,10,9,8,7,6,5,4,3,2,1)(__VA_ARGS__))


    #define ORM_CMS_SITELOG_SET_VAL_FIELD(field) \
    if (http::str_colname_casecmp(_orm_name , #field)) { \
        http::try_set_val(field, _buf, _length, _field_type); \
        return; \
    }
    
    
    #define ORM_CMS_SITELOG_SET_VAL_1(c1) \
        ORM_CMS_SITELOG_SET_VAL_FIELD(c1)
    
    
    #define ORM_CMS_SITELOG_SET_VAL_2(c1,c2) \
        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_SET_VAL_1(c1)) \
        ORM_CMS_SITELOG_SET_VAL_FIELD(c2)
        
        
    #define ORM_CMS_SITELOG_SET_VAL_3(c1,c2,c3) \
        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_SET_VAL_2(c1,c2)) \
        ORM_CMS_SITELOG_SET_VAL_FIELD(c3)
        
        
    #define ORM_CMS_SITELOG_SET_VAL_4(c1,c2,c3,c4) \
        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_SET_VAL_3(c1,c2,c3)) \
        ORM_CMS_SITELOG_SET_VAL_FIELD(c4)
        
        
    #define ORM_CMS_SITELOG_SET_VAL_5(c1,c2,c3,c4,c5) \
        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_SET_VAL_4(c1,c2,c3,c4)) \
        ORM_CMS_SITELOG_SET_VAL_FIELD(c5)
        
        
    #define ORM_CMS_SITELOG_SET_VAL_6(c1,c2,c3,c4,c5,c6) \
        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_SET_VAL_5(c1,c2,c3,c4,c5)) \
        ORM_CMS_SITELOG_SET_VAL_FIELD(c6)
        
        
    #define ORM_CMS_SITELOG_SET_VAL_7(c1,c2,c3,c4,c5,c6,c7) \
        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_SET_VAL_6(c1,c2,c3,c4,c5,c6)) \
        ORM_CMS_SITELOG_SET_VAL_FIELD(c7)
        
        
    #define ORM_CMS_SITELOG_SET_VAL_8(c1,c2,c3,c4,c5,c6,c7,c8) \
        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_SET_VAL_7(c1,c2,c3,c4,c5,c6,c7)) \
        ORM_CMS_SITELOG_SET_VAL_FIELD(c8)
        
        
    #define ORM_CMS_SITELOG_SET_VAL_9(c1,c2,c3,c4,c5,c6,c7,c8,c9) \
        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_SET_VAL_8(c1,c2,c3,c4,c5,c6,c7,c8)) \
        ORM_CMS_SITELOG_SET_VAL_FIELD(c9)
        
        
    #define ORM_CMS_SITELOG_SET_VAL_10(c1,c2,c3,c4,c5,c6,c7,c8,c9,c10) \
        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_SET_VAL_9(c1,c2,c3,c4,c5,c6,c7,c8,c9)) \
        ORM_CMS_SITELOG_SET_VAL_FIELD(c10)
        
        
    #define ORM_CMS_SITELOG_SET_VAL_11(c1,c2,c3,c4,c5,c6,c7,c8,c9,c10,c11) \
        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_SET_VAL_10(c1,c2,c3,c4,c5,c6,c7,c8,c9,c10)) \
        ORM_CMS_SITELOG_SET_VAL_FIELD(c11)
        
        
    #define ORM_CMS_SITELOG_SET_VAL_12(c1,c2,c3,c4,c5,c6,c7,c8,c9,c10,c11,c12) \
        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_SET_VAL_11(c1,c2,c3,c4,c5,c6,c7,c8,c9,c10,c11)) \
        ORM_CMS_SITELOG_SET_VAL_FIELD(c12)
        
        
    #define ORM_CMS_SITELOG_SET_VAL_13(c1,c2,c3,c4,c5,c6,c7,c8,c9,c10,c11,c12,c13) \
        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_SET_VAL_12(c1,c2,c3,c4,c5,c6,c7,c8,c9,c10,c11,c12)) \
        ORM_CMS_SITELOG_SET_VAL_FIELD(c13)
        
        
    #define ORM_CMS_SITELOG_SET_VAL_14(c1,c2,c3,c4,c5,c6,c7,c8,c9,c10,c11,c12,c13,c14) \
        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_SET_VAL_13(c1,c2,c3,c4,c5,c6,c7,c8,c9,c10,c11,c12,c13)) \
        ORM_CMS_SITELOG_SET_VAL_FIELD(c14)
        
        
    #define ORM_CMS_SITELOG_SET_VAL_15(c1,c2,c3,c4,c5,c6,c7,c8,c9,c10,c11,c12,c13,c14,c15) \
        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_SET_VAL_14(c1,c2,c3,c4,c5,c6,c7,c8,c9,c10,c11,c12,c13,c14)) \
        ORM_CMS_SITELOG_SET_VAL_FIELD(c15)
        
        
    #define ORM_CMS_SITELOG_SET_VAL_16(c1,c2,c3,c4,c5,c6,c7,c8,c9,c10,c11,c12,c13,c14,c15,c16) \
        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_SET_VAL_15(c1,c2,c3,c4,c5,c6,c7,c8,c9,c10,c11,c12,c13,c14,c15)) \
        ORM_CMS_SITELOG_SET_VAL_FIELD(c16)
        
        
    #define ORM_CMS_SITELOG_SET_VAL_N(_1,_2,_3,_4,_5,_6,_7,_8,_9,_10,_11,_12,_13,_14,_15,_16,N,...) \
        ORM_CMS_SITELOG_CAT(ORM_CMS_SITELOG_SET_VAL_, N)
    
    
    #define ORM_CMS_SITELOG_SET_VAL_FIELDS(...) \
        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_SET_VAL_N(__VA_ARGS__,16,15,14,13,12,11,10,9,8,7,6,5,4,3,2,1)(__VA_ARGS__))
    
    
    #define ORM_CMS_SITELOG_SET_VAL_CUSTOM_FIELDS(...) \
        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_SET_VAL_FIELDS(ORM_CMS_SITELOG_UNWRAP __VA_ARGS__))
    
    
    #define ORM_CMS_SITELOG_DEFINE_STRUCT(StructName, ...) \
        namespace orm::cms::sitelog_info { \
            struct StructName { \
                ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBERS(__VA_ARGS__)) \
                \
                std::string to_json() const { \
                std::ostringstream oss; \
                oss << '{'; \
                ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_BODY(__VA_ARGS__)); \
                oss << '}'; \
                return oss.str(); \
            } \
            void set_val(const std::string& _orm_name, \
                        const unsigned char* _buf,size_t _length,[[maybe_unused]] unsigned char _field_type) { \
                        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_SET_VAL_FIELDS(__VA_ARGS__)) \
            } \
            }; \
            std::string to_json(const std::vector<StructName> &vec_){\
            std::ostringstream oss; \
                oss << '['; \
                for(unsigned int i=0; i<vec_.size(); i++){ \
                    if(i>0) oss << ','; \
                    oss << vec_[i].to_json(); \
                }\
                oss << ']'; \
                return oss.str(); }\
       }
        
    
    #define ORM_CMS_SITELOG_SELF_STRUCT(StructName, CustomDecl, CustomNames, ...) \
        namespace orm::cms::sitelog_info { \
            struct StructName { \
                ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBERS(__VA_ARGS__)) \
                CustomDecl \
                \
                std::string to_json() const { \
                std::ostringstream oss; \
                oss << '{'; \
                ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_BODY(__VA_ARGS__)); \
                ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM(ORM_CMS_SITELOG_UNWRAP CustomNames));  \
                oss << '}'; \
                return oss.str(); \
            } \
            \
            void set_val(const std::string& _orm_name, \
                        const unsigned char* _buf,size_t _length,[[maybe_unused]] unsigned char _field_type) { \
                        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_SET_VAL_FIELDS(__VA_ARGS__)) \
                ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_SET_VAL_CUSTOM_FIELDS(CustomNames)) \
            } \
            }; \
            std::string to_json(const std::vector<StructName> &vec_){\
            std::ostringstream oss; \
                oss << '['; \
                for(unsigned int i=0; i<vec_.size(); i++){ \
                    if(i>0) oss << ','; \
                    oss << vec_[i].to_json(); \
                }\
                oss << ']'; \
                return oss.str(); }\
       }
        
    
    #define ORM_CMS_SITELOG_TREE_STRUCT(StructName, ...) \
        namespace orm::cms::sitelog_info { \
            struct StructName { \
                ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBERS(__VA_ARGS__)) \
                std::vector<StructName> children; \
                \
                std::string to_json() const { \
                std::ostringstream oss; \
                oss << '{'; \
                ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_BODY(__VA_ARGS__)); \
                oss << ",\"children\":["; \
                for(unsigned int i=0;i< children.size(); i++){ \
                    if(i>0) oss << ','; \
                    oss << children[i].to_json(); \
                }\
                oss << ']'; \
                oss << '}'; \
                return oss.str(); \
                }\
                \
                void set_val(const std::string& _orm_name, \
                        const unsigned char* _buf,size_t _length,[[maybe_unused]] unsigned char _field_type) { \
                        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_SET_VAL_FIELDS(__VA_ARGS__)) \
                } \
            }; \
            std::string to_json(const std::vector<StructName> &vec_){\
            std::ostringstream oss; \
                oss << '['; \
                for(unsigned int i=0; i<vec_.size(); i++){ \
                    if(i>0) oss << ','; \
                    oss << vec_[i].to_json(); \
                }\
                oss << ']'; \
                return oss.str(); }\
       }
        
    
    #define ORM_CMS_SITELOG_TREE_PTR_STRUCT(StructName, ...) \
        namespace orm::cms::sitelog_info { \
            struct StructName { \
                ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBERS(__VA_ARGS__)) \
                std::vector<std::unique_ptr<StructName>> children; \
                \
                std::string to_json() const { \
                std::ostringstream oss; \
                oss << '{'; \
                ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_BODY(__VA_ARGS__)); \
                oss << ",\"children\":["; \
                for(unsigned int i=0;i< children.size(); i++){ \
                    if(i>0) oss << ','; \
                    oss << children[i]->to_json(); \
                }\
                oss << ']'; \
                oss << '}'; \
                return oss.str(); \
                }\
                \
                void set_val(const std::string& _orm_name, \
                        const unsigned char* _buf,size_t _length,[[maybe_unused]] unsigned char _field_type) { \
                        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_SET_VAL_FIELDS(__VA_ARGS__)) \
                } \
            }; \
            std::string to_json(const std::vector<StructName> &vec_){\
            std::ostringstream oss; \
                oss << '['; \
                for(unsigned int i=0; i<vec_.size(); i++){ \
                    if(i>0) oss << ','; \
                    oss << vec_[i].to_json(); \
                }\
                oss << ']'; \
                return oss.str(); }\
       }
        
    
    #define ORM_CMS_SITELOG_CUST_STRUCT(StructName, CustomDecl, CustomNames, ...) \
        namespace orm::cms::sitelog_info { \
            struct StructName { \
                ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_PROJ_MEMBERS(__VA_ARGS__)) \
                CustomDecl \
                std::vector<std::unique_ptr<StructName>> children; \
                \
                std::string to_json() const { \
                std::ostringstream oss; \
                oss << '{'; \
                ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_BODY(__VA_ARGS__)); \
    ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_TO_JSON_CUSTOM(ORM_CMS_SITELOG_UNWRAP CustomNames));  \
                oss << ",\"children\":["; \
                for(unsigned int i=0;i< children.size(); i++){ \
                    if(i>0) oss << ','; \
                    oss << children[i]->to_json(); \
                }\
                oss << ']'; \
                oss << '}'; \
                return oss.str(); \
                }\
                \
                void set_val(const std::string& _orm_name, \
                        const unsigned char* _buf,size_t _length,[[maybe_unused]] unsigned char _field_type) { \
                        ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_SET_VAL_FIELDS(__VA_ARGS__)) \
                    ORM_CMS_SITELOG_EXPAND(ORM_CMS_SITELOG_SET_VAL_CUSTOM_FIELDS(CustomNames)) \
                } \
            }; \
            std::string to_json(const std::vector<StructName> &vec_){\
            std::ostringstream oss; \
                oss << '['; \
                for(unsigned int i=0; i<vec_.size(); i++){ \
                    if(i>0) oss << ','; \
                    oss << vec_[i].to_json(); \
                }\
                oss << ']'; \
                return oss.str(); }\
       }
        
    inline constexpr std::array<std::string_view,17> col_names={"logid","userid","memberid","ipport","httpv","seqnum","ipaddress","visittime","dateid","useragent","referer","cururl","keywords","hostname","hostsource","derefererurl","deurl"};
	static constexpr std::array<unsigned char,17> col_types={3,3,3,3,1,3,253,3,3,253,252,252,253,253,253,252,252};
	static constexpr std::array<unsigned int,17> col_length={0,0,0,0,0,0,60,0,0,512,0,0,256,72,72,0,0};
	static constexpr std::array<unsigned char,17> col_decimals={0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
	static constexpr std::array<bool,17> col_null={false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,false};
	static constexpr std::array<bool,17> col_indexed={true,true,false,false,false,false,false,false,false,false,false,false,false,false,false,false,false};
	static constexpr std::string_view auto_pk_name ="logid";
	static constexpr int auto_pk_index = 0;

}

struct sitelog_base
{
    using cols = sitelog_info::cols;
      sitelog_info::meta data;
    std::vector<sitelog_info::meta> record;
static constexpr std::string_view _rmstag="cms";//this value must be default or tag value, tag in mysqlconnect config file .
std::vector<sitelog_info::meta>::iterator begin(){     return record.begin(); }
std::vector<sitelog_info::meta>::iterator end(){     return record.end(); }
std::vector<sitelog_info::meta>::const_iterator begin() const{     return record.begin(); }
std::vector<sitelog_info::meta>::const_iterator end() const{     return record.end(); }
std::string tablename="sitelog";
static constexpr std::string_view org_tablename="sitelog";
static constexpr std::string_view modelname="Sitelog";
	static constexpr std::array<bool,17> col_need_quote={false,false,false,false,false,false,true,false,false,true,true,true,true,true,true,true,true};

            std::bitset<17> dirty_bits;
            void clear_dirty() noexcept {
                dirty_bits.reset();
            }

            void set_dirty(std::size_t idx) noexcept {
                if(idx < 17)
                dirty_bits.set(idx);
            }

            [[nodiscard]] std::vector<unsigned char> get_dirty_indices() const noexcept {
                std::vector<unsigned char> result;
                for (std::size_t i = 0; i < dirty_bits.size(); ++i) {
                    if (dirty_bits.test(i)) {
                        result.push_back(static_cast<unsigned char>(i));
                    }
                }
                return result;
            }

            [[nodiscard]] std::vector<std::string_view> get_dirty_names() const
            {
                std::vector<std::string_view> result;
                result.reserve(dirty_bits.size()); // 预分配
                for (size_t i = 0; i < dirty_bits.size(); ++i) {
                    if (dirty_bits.test(i)) {
                        result.push_back(sitelog_info::col_names[i]);
                    }
                }
                return result;
            }

            [[nodiscard]] std::string get_dirty_names_str(std::string_view sep = ",") const
            {
                auto names = get_dirty_names();

                if (names.empty()) {
                    return {};
                }
                
                std::size_t total_len = 0;
                for (const auto& name : names) {
                    total_len += name.size();
                }
                total_len += sep.size() * (names.size() - 1);

                std::string result;
                result.reserve(total_len);

                bool first = true;
                for (const auto& name : names) {
                    if (!first) {
                        result.append(sep);
                    }
                    result.append(name);
                    first = false;
                }
                return result;
            }
    
	  [[nodiscard]] static constexpr unsigned char findcolpos(std::string_view coln) noexcept {
            if(coln.size()==0)
            {
                return 255;
            }
		    unsigned char  bi= static_cast<unsigned char>(coln[0]);
         

	         if(bi<91&&bi>64){
	         bi+=32;
	         }
	         switch(bi){

         case 'c':
   	 return 11;
break;
case 'd':
 switch(coln.size()){  
case 5:
   	 return 16;
break;
case 6:
   	 return 8;
break;
case 12:
   	 return 15;
break;
 }
 break;
case 'h':
 switch(coln.size()){  
case 5:
   	 return 4;
break;
case 8:
   	 return 13;
break;
case 10:
   	 return 14;
break;
 }
 break;
case 'i':
 switch(coln.size()){  
case 6:
   	 return 3;
break;
case 9:
   	 return 6;
break;
 }
 break;
case 'k':
   	 return 12;
break;
case 'l':
   	 return 0;
break;
case 'm':
   	 return 2;
break;
case 'r':
   	 return 10;
break;
case 's':
   	 return 5;
break;
case 'u':
 switch(coln.size()){  
case 6:
   	 return 1;
break;
case 9:
   	 return 9;
break;
 }
 break;
case 'v':
   	 return 7;
break;

             }
             return 255;
           }
         
    int size(){ return record.size(); }   

    std::string getPKname(){ 
       return "logid";
}

      void record_reset()
      {
            record.clear();     
      }
      void data_reset(){
     sitelog_info::meta metatemp;    
            data = metatemp; 
      }
      
      std::string soft_remove_sql([[maybe_unused]] const std::string &fieldsql){
          std::string temp;
     
         return temp;
     }
     

  inline  std::string stringaddslash(std::string_view content){
        std::string temp;
        temp.reserve(content.size());
        for(unsigned int i=0;i<content.size();i++){
            if(content[i]=='\''){
                temp.append("\\'");
                continue;
            }else if(content[i]=='"'){
                temp.append("\\\"");
                continue;
            }else if(content[i]=='\\'){
                temp.append("\\\\");
                continue;
            }
            temp.push_back(content[i]);
        }
        return temp;
   }  
  inline  std::string jsonaddslash(std::string_view content){
        std::string temp;
        temp.reserve(content.size());
        for(unsigned int i=0;i<content.size();i++){
            if(content[i]=='"'){
                temp.append("\\\"");
                continue;
            }
            else if(content[i]=='\\'){
                temp.append("\\\\");
                continue;
            }
            temp.push_back(content[i]);
        }
        return temp;
   }  

   std::string make_data_insert_sql(){
        unsigned int j=0;
        std::ostringstream tempsql;
        tempsql<<"INSERT INTO ";
        tempsql<<tablename;
        tempsql<<" (";
        for(;j<sitelog_info::col_names.size();j++){
                if(j>0){
                    tempsql<<",";
                }else{
                   // tempsql<<"`";
                }
                tempsql<<sitelog_info::col_names[j];
        }
        if(j>0){
            //tempsql<<"`";
        }
        tempsql<<") VALUES (";

        if(data.logid==0){
tempsql<<"null";
 }else{ 
	tempsql<<std::to_string(data.logid);
}
if(data.userid==0){
	tempsql<<",0";
 }else{ 
	tempsql<<","<<std::to_string(data.userid);
}
if(data.memberid==0){
	tempsql<<",0";
 }else{ 
	tempsql<<","<<std::to_string(data.memberid);
}
if(data.ipport==0){
	tempsql<<",0";
 }else{ 
	tempsql<<","<<std::to_string(data.ipport);
}
if(data.httpv==0){
	tempsql<<",0";
 }else{ 
	tempsql<<","<<std::to_string(data.httpv);
}
if(data.seqnum==0){
	tempsql<<",0";
 }else{ 
	tempsql<<","<<std::to_string(data.seqnum);
}
tempsql<<",'"<<stringaddslash(data.ipaddress)<<"'";
if(data.visittime==0){
	tempsql<<",0";
 }else{ 
	tempsql<<","<<std::to_string(data.visittime);
}
if(data.dateid==0){
	tempsql<<",0";
 }else{ 
	tempsql<<","<<std::to_string(data.dateid);
}
tempsql<<",'"<<stringaddslash(data.useragent)<<"'";
tempsql<<",'"<<stringaddslash(data.referer)<<"'";
tempsql<<",'"<<stringaddslash(data.cururl)<<"'";
tempsql<<",'"<<stringaddslash(data.keywords)<<"'";
tempsql<<",'"<<stringaddslash(data.hostname)<<"'";
tempsql<<",'"<<stringaddslash(data.hostsource)<<"'";
tempsql<<",'"<<stringaddslash(data.derefererurl)<<"'";
tempsql<<",'"<<stringaddslash(data.deurl)<<"'";
tempsql<<")";

     
       return tempsql.str();
   } 
      
      std::string make_data_insert_sql(const sitelog_info::meta &insert_data){
        unsigned int j=0;
        std::ostringstream tempsql;
        tempsql<<"INSERT INTO ";
        tempsql<<tablename;
        tempsql<<" (";
        for(;j<sitelog_info::col_names.size();j++){
                if(j>0){
                    tempsql<<",";
                }else{
                    //tempsql<<"`";
                }
                tempsql<<sitelog_info::col_names[j];
        }
        if(j>0){
           // tempsql<<"`";
        }
        tempsql<<") VALUES (";

        if(insert_data.logid==0){
tempsql<<"null";
 }else{ 
	tempsql<<std::to_string(insert_data.logid);
}
if(insert_data.userid==0){
	tempsql<<",0";
 }else{ 
	tempsql<<","<<std::to_string(insert_data.userid);
}
if(insert_data.memberid==0){
	tempsql<<",0";
 }else{ 
	tempsql<<","<<std::to_string(insert_data.memberid);
}
if(insert_data.ipport==0){
	tempsql<<",0";
 }else{ 
	tempsql<<","<<std::to_string(insert_data.ipport);
}
if(insert_data.httpv==0){
	tempsql<<",0";
 }else{ 
	tempsql<<","<<std::to_string(insert_data.httpv);
}
if(insert_data.seqnum==0){
	tempsql<<",0";
 }else{ 
	tempsql<<","<<std::to_string(insert_data.seqnum);
}
tempsql<<",'"<<stringaddslash(insert_data.ipaddress)<<"'";
if(insert_data.visittime==0){
	tempsql<<",0";
 }else{ 
	tempsql<<","<<std::to_string(insert_data.visittime);
}
if(insert_data.dateid==0){
	tempsql<<",0";
 }else{ 
	tempsql<<","<<std::to_string(insert_data.dateid);
}
tempsql<<",'"<<stringaddslash(insert_data.useragent)<<"'";
tempsql<<",'"<<stringaddslash(insert_data.referer)<<"'";
tempsql<<",'"<<stringaddslash(insert_data.cururl)<<"'";
tempsql<<",'"<<stringaddslash(insert_data.keywords)<<"'";
tempsql<<",'"<<stringaddslash(insert_data.hostname)<<"'";
tempsql<<",'"<<stringaddslash(insert_data.hostsource)<<"'";
tempsql<<",'"<<stringaddslash(insert_data.derefererurl)<<"'";
tempsql<<",'"<<stringaddslash(insert_data.deurl)<<"'";
tempsql<<")";

     
       return tempsql.str();
   } 
       
    std::string make_vector_insert_sql(const std::vector<sitelog_info::meta> &insert_data){
        unsigned int j=0;
        std::ostringstream tempsql;
        tempsql<<"INSERT INTO ";
        tempsql<<tablename;
        tempsql<<" (";
        for(;j<sitelog_info::col_names.size();j++){
                if(j>0){
                    tempsql<<",";
                }else{
                   // tempsql<<"`";
                }
                tempsql<<sitelog_info::col_names[j];
        }
        if(j>0){
           //tempsql<<"`";
        }
        tempsql<<") VALUES ";

        for(unsigned int i=0;i<insert_data.size();i++)
        {
            if(i>0)
            {
                tempsql<<",";	
            }
            tempsql<<"(";

            	if(insert_data[i].logid==0){
	tempsql<<"null";
	 }else{ 
	tempsql<<std::to_string(insert_data[i].logid);
	}
	if(insert_data[i].userid==0){
	tempsql<<",0";
	 }else{ 
	tempsql<<","<<std::to_string(insert_data[i].userid);
	}
	if(insert_data[i].memberid==0){
	tempsql<<",0";
	 }else{ 
	tempsql<<","<<std::to_string(insert_data[i].memberid);
	}
	if(insert_data[i].ipport==0){
	tempsql<<",0";
	 }else{ 
	tempsql<<","<<std::to_string(insert_data[i].ipport);
	}
	if(insert_data[i].httpv==0){
	tempsql<<",0";
	 }else{ 
	tempsql<<","<<std::to_string(insert_data[i].httpv);
	}
	if(insert_data[i].seqnum==0){
	tempsql<<",0";
	 }else{ 
	tempsql<<","<<std::to_string(insert_data[i].seqnum);
	}
		tempsql<<",'"<<stringaddslash(insert_data[i].ipaddress)<<"'";
	if(insert_data[i].visittime==0){
	tempsql<<",0";
	 }else{ 
	tempsql<<","<<std::to_string(insert_data[i].visittime);
	}
	if(insert_data[i].dateid==0){
	tempsql<<",0";
	 }else{ 
	tempsql<<","<<std::to_string(insert_data[i].dateid);
	}
		tempsql<<",'"<<stringaddslash(insert_data[i].useragent)<<"'";
		tempsql<<",'"<<stringaddslash(insert_data[i].referer)<<"'";
		tempsql<<",'"<<stringaddslash(insert_data[i].cururl)<<"'";
		tempsql<<",'"<<stringaddslash(insert_data[i].keywords)<<"'";
		tempsql<<",'"<<stringaddslash(insert_data[i].hostname)<<"'";
		tempsql<<",'"<<stringaddslash(insert_data[i].hostsource)<<"'";
		tempsql<<",'"<<stringaddslash(insert_data[i].derefererurl)<<"'";
		tempsql<<",'"<<stringaddslash(insert_data[i].deurl)<<"'";
		tempsql<<")";
	 } 

     
       return tempsql.str();
   } 
       
    std::string make_update_sql(std::string_view field){
        std::ostringstream tempsql;
        tempsql<<"UPDATE ";
        tempsql<<tablename;
        tempsql<<" SET ";

        bool isall=false;
        if(field.empty()){
            isall=true;
        }
        if(isall){

        if(data.logid==0){
	tempsql<<"logid=0";
 }else{ 
	tempsql<<"logid="<<std::to_string(data.logid);
}
if(data.userid==0){
	tempsql<<",userid=0";
 }else{ 
	tempsql<<",userid="<<std::to_string(data.userid);
}
if(data.memberid==0){
	tempsql<<",memberid=0";
 }else{ 
	tempsql<<",memberid="<<std::to_string(data.memberid);
}
if(data.ipport==0){
	tempsql<<",ipport=0";
 }else{ 
	tempsql<<",ipport="<<std::to_string(data.ipport);
}
if(data.httpv==0){
	tempsql<<",httpv=0";
 }else{ 
	tempsql<<",httpv="<<std::to_string(data.httpv);
}
if(data.seqnum==0){
	tempsql<<",seqnum=0";
 }else{ 
	tempsql<<",seqnum="<<std::to_string(data.seqnum);
}
tempsql<<",ipaddress='"<<stringaddslash(data.ipaddress)<<"'";
if(data.visittime==0){
	tempsql<<",visittime=0";
 }else{ 
	tempsql<<",visittime="<<std::to_string(data.visittime);
}
if(data.dateid==0){
	tempsql<<",dateid=0";
 }else{ 
	tempsql<<",dateid="<<std::to_string(data.dateid);
}
tempsql<<",useragent='"<<stringaddslash(data.useragent)<<"'";
tempsql<<",referer='"<<stringaddslash(data.referer)<<"'";
tempsql<<",cururl='"<<stringaddslash(data.cururl)<<"'";
tempsql<<",keywords='"<<stringaddslash(data.keywords)<<"'";
tempsql<<",hostname='"<<stringaddslash(data.hostname)<<"'";
tempsql<<",hostsource='"<<stringaddslash(data.hostsource)<<"'";
tempsql<<",derefererurl='"<<stringaddslash(data.derefererurl)<<"'";
tempsql<<",deurl='"<<stringaddslash(data.deurl)<<"'";
 }else{ 

     
  unsigned int jj=0;
                  std::string keyname;
                  std::vector<unsigned char> keypos;
                  for(;jj<field.size();jj++){
                        if(field[jj]==','){
                                unsigned char bpos_i=findcolpos(keyname);
                               keypos.emplace_back(bpos_i); 
#ifdef DEBUG
                    if (bpos_i == 255)
                    {
                        std::cout << "\033[1m\033[31m-----------\n"
                                  << keyname << " not in " << tablename << " table Field.\n-----------\033[0m"
                                  << std::endl;
                    }
#endif                               
                               keyname.clear();
                             continue;   
                        }
                        if(field[jj]==0x20){

                             continue;   
                        }
                        keyname.push_back(field[jj]);

                  }  
                 if(keyname.size()>0){
                                unsigned char bpos_i=findcolpos(keyname);
 #ifdef DEBUG
                    if (bpos_i == 255)
                    {
                        std::cout << "\033[1m\033[31m-----------\n"
                                  << keyname << " not in " << tablename << " table Field.\n-----------\033[0m"
                                  << std::endl;
                    }
#endif                                       
                                keypos.emplace_back(bpos_i); 
                                keyname.clear();
                 }
                 for(jj=0;jj<keypos.size();jj++){
                       switch(keypos[jj]){

         case 0:
 if(jj>0){ tempsql<<","; } 
if(data.logid==0){
	tempsql<<"logid=0";
 }else{ 
	tempsql<<"logid="<<std::to_string(data.logid);
}
 break;
 case 1:
 if(jj>0){ tempsql<<","; } 
if(data.userid==0){
	tempsql<<"userid=0";
 }else{ 
	tempsql<<"userid="<<std::to_string(data.userid);
}
 break;
 case 2:
 if(jj>0){ tempsql<<","; } 
if(data.memberid==0){
	tempsql<<"memberid=0";
 }else{ 
	tempsql<<"memberid="<<std::to_string(data.memberid);
}
 break;
 case 3:
 if(jj>0){ tempsql<<","; } 
if(data.ipport==0){
	tempsql<<"ipport=0";
 }else{ 
	tempsql<<"ipport="<<std::to_string(data.ipport);
}
 break;
 case 4:
 if(jj>0){ tempsql<<","; } 
if(data.httpv==0){
	tempsql<<"httpv=0";
 }else{ 
	tempsql<<"httpv="<<std::to_string(data.httpv);
}
 break;
 case 5:
 if(jj>0){ tempsql<<","; } 
if(data.seqnum==0){
	tempsql<<"seqnum=0";
 }else{ 
	tempsql<<"seqnum="<<std::to_string(data.seqnum);
}
 break;
 case 6:
 if(jj>0){ tempsql<<","; } 
tempsql<<"ipaddress='"<<stringaddslash(data.ipaddress)<<"'";
 break;
 case 7:
 if(jj>0){ tempsql<<","; } 
if(data.visittime==0){
	tempsql<<"visittime=0";
 }else{ 
	tempsql<<"visittime="<<std::to_string(data.visittime);
}
 break;
 case 8:
 if(jj>0){ tempsql<<","; } 
if(data.dateid==0){
	tempsql<<"dateid=0";
 }else{ 
	tempsql<<"dateid="<<std::to_string(data.dateid);
}
 break;
 case 9:
 if(jj>0){ tempsql<<","; } 
tempsql<<"useragent='"<<stringaddslash(data.useragent)<<"'";
 break;
 case 10:
 if(jj>0){ tempsql<<","; } 
tempsql<<"referer='"<<stringaddslash(data.referer)<<"'";
 break;
 case 11:
 if(jj>0){ tempsql<<","; } 
tempsql<<"cururl='"<<stringaddslash(data.cururl)<<"'";
 break;
 case 12:
 if(jj>0){ tempsql<<","; } 
tempsql<<"keywords='"<<stringaddslash(data.keywords)<<"'";
 break;
 case 13:
 if(jj>0){ tempsql<<","; } 
tempsql<<"hostname='"<<stringaddslash(data.hostname)<<"'";
 break;
 case 14:
 if(jj>0){ tempsql<<","; } 
tempsql<<"hostsource='"<<stringaddslash(data.hostsource)<<"'";
 break;
 case 15:
 if(jj>0){ tempsql<<","; } 
tempsql<<"derefererurl='"<<stringaddslash(data.derefererurl)<<"'";
 break;
 case 16:
 if(jj>0){ tempsql<<","; } 
tempsql<<"deurl='"<<stringaddslash(data.deurl)<<"'";
 break;

     
                  default:
                                ;
                     }
                 }   

            }        

        return tempsql.str();
   } 
   
   std::string make_update_dirty_sql()
   {
    std::ostringstream tempsql;
    tempsql << "UPDATE " << tablename << " SET ";

    constexpr std::size_t total = sitelog_info::col_names.size();

    bool first = true;
    for (std::size_t idx = 0; idx < total; ++idx) {
        if (dirty_bits.test(idx)) {
            if (idx < total) {
                if (!first) tempsql << ",";
                switch (idx) {
                    case 0:
                        if(data.logid==0){
                            tempsql<<"logid=0";
                        }else{ 
                            tempsql<<"logid="<<std::to_string(data.logid);
                        }
                        break;
                    case 1:
                        if(data.userid==0){
                            tempsql<<"userid=0";
                        }else{ 
                            tempsql<<"userid="<<std::to_string(data.userid);
                        }
                        break;
                    case 2:
                        if(data.memberid==0){
                            tempsql<<"memberid=0";
                        }else{ 
                            tempsql<<"memberid="<<std::to_string(data.memberid);
                        }
                        break;
                    case 3:
                        if(data.ipport==0){
                            tempsql<<"ipport=0";
                        }else{ 
                            tempsql<<"ipport="<<std::to_string(data.ipport);
                        }
                        break;
                    case 4:
                        if(data.httpv==0){
                            tempsql<<"httpv=0";
                        }else{ 
                            tempsql<<"httpv="<<std::to_string(data.httpv);
                        }
                        break;
                    case 5:
                        if(data.seqnum==0){
                            tempsql<<"seqnum=0";
                        }else{ 
                            tempsql<<"seqnum="<<std::to_string(data.seqnum);
                        }
                        break;
                    case 6:
                        tempsql<<"ipaddress='"<<stringaddslash(data.ipaddress)<<"'";
                        break;
                    case 7:
                        if(data.visittime==0){
                            tempsql<<"visittime=0";
                        }else{ 
                            tempsql<<"visittime="<<std::to_string(data.visittime);
                        }
                        break;
                    case 8:
                        if(data.dateid==0){
                            tempsql<<"dateid=0";
                        }else{ 
                            tempsql<<"dateid="<<std::to_string(data.dateid);
                        }
                        break;
                    case 9:
                        tempsql<<"useragent='"<<stringaddslash(data.useragent)<<"'";
                        break;
                    case 10:
                        tempsql<<"referer='"<<stringaddslash(data.referer)<<"'";
                        break;
                    case 11:
                        tempsql<<"cururl='"<<stringaddslash(data.cururl)<<"'";
                        break;
                    case 12:
                        tempsql<<"keywords='"<<stringaddslash(data.keywords)<<"'";
                        break;
                    case 13:
                        tempsql<<"hostname='"<<stringaddslash(data.hostname)<<"'";
                        break;
                    case 14:
                        tempsql<<"hostsource='"<<stringaddslash(data.hostsource)<<"'";
                        break;
                    case 15:
                        tempsql<<"derefererurl='"<<stringaddslash(data.derefererurl)<<"'";
                        break;
                    case 16:
                        tempsql<<"deurl='"<<stringaddslash(data.deurl)<<"'";
                        break;
                }
                first = false;
            }
        }
    }
    if (first) return "";
    return tempsql.str();
   } 

    std::string make_record_replace_sql()
    {
        unsigned int j = 0;
        std::ostringstream tempsql;
            tempsql << "REPLACE INTO ";
        tempsql << tablename;
        tempsql << " (";
        for (; j < sitelog_info::col_names.size(); j++)
        {
            if (j > 0)
            {
                tempsql << ",";
            }
            else
            {
                tempsql << "";
            }
            tempsql << sitelog_info::col_names[j];
        }
        if (j > 0)
        {
            tempsql << "";
        }
        tempsql << ") VALUES ";

        for (unsigned int i = 0; i < record.size(); i++)
        {
            if (i > 0)
            {
                tempsql << ",\n";
            }
            tempsql << "(";
            	if(record[i].logid==0){
	tempsql<<"null";
	 }else{ 
	tempsql<<std::to_string(record[i].logid);
	}
	if(record[i].userid==0){
	tempsql<<",0";
	 }else{ 
	tempsql<<","<<std::to_string(record[i].userid);
	}
	if(record[i].memberid==0){
	tempsql<<",0";
	 }else{ 
	tempsql<<","<<std::to_string(record[i].memberid);
	}
	if(record[i].ipport==0){
	tempsql<<",0";
	 }else{ 
	tempsql<<","<<std::to_string(record[i].ipport);
	}
	if(record[i].httpv==0){
	tempsql<<",0";
	 }else{ 
	tempsql<<","<<std::to_string(record[i].httpv);
	}
	if(record[i].seqnum==0){
	tempsql<<",0";
	 }else{ 
	tempsql<<","<<std::to_string(record[i].seqnum);
	}
	tempsql<<",'"<<stringaddslash(record[i].ipaddress)<<"'";
	if(record[i].visittime==0){
	tempsql<<",0";
	 }else{ 
	tempsql<<","<<std::to_string(record[i].visittime);
	}
	if(record[i].dateid==0){
	tempsql<<",0";
	 }else{ 
	tempsql<<","<<std::to_string(record[i].dateid);
	}
	tempsql<<",'"<<stringaddslash(record[i].useragent)<<"'";
	tempsql<<",'"<<stringaddslash(record[i].referer)<<"'";
	tempsql<<",'"<<stringaddslash(record[i].cururl)<<"'";
	tempsql<<",'"<<stringaddslash(record[i].keywords)<<"'";
	tempsql<<",'"<<stringaddslash(record[i].hostname)<<"'";
	tempsql<<",'"<<stringaddslash(record[i].hostsource)<<"'";
	tempsql<<",'"<<stringaddslash(record[i].derefererurl)<<"'";
	tempsql<<",'"<<stringaddslash(record[i].deurl)<<"'";
	tempsql<<")";
  }
 
 return tempsql.str();
}

    std::string make_record_into_sql(std::string_view field)
    {
        unsigned int j = 0;
        std::ostringstream tempsql;
        tempsql << "INSERT INTO ";
        tempsql << tablename;
        tempsql << " (";
        for (; j < sitelog_info::col_names.size(); j++)
        {
            if (j > 0)
            {
                tempsql << ",";
            }
            else
            {
                tempsql << "";
            }
            tempsql << sitelog_info::col_names[j];
        }
        if (j > 0)
        {
            tempsql << "";
        }
        tempsql << ") VALUES ";

        for (unsigned int i = 0; i < record.size(); i++)
        {
            if (i > 0)
            {
                tempsql << ",\n";
            }
            tempsql << "(";
            	if(record[i].logid==0){
	tempsql<<"null";
	 }else{ 
	tempsql<<std::to_string(record[i].logid);
	}
	if(record[i].userid==0){
	tempsql<<",0";
	 }else{ 
	tempsql<<","<<std::to_string(record[i].userid);
	}
	if(record[i].memberid==0){
	tempsql<<",0";
	 }else{ 
	tempsql<<","<<std::to_string(record[i].memberid);
	}
	if(record[i].ipport==0){
	tempsql<<",0";
	 }else{ 
	tempsql<<","<<std::to_string(record[i].ipport);
	}
	if(record[i].httpv==0){
	tempsql<<",0";
	 }else{ 
	tempsql<<","<<std::to_string(record[i].httpv);
	}
	if(record[i].seqnum==0){
	tempsql<<",0";
	 }else{ 
	tempsql<<","<<std::to_string(record[i].seqnum);
	}
	tempsql<<",'"<<stringaddslash(record[i].ipaddress)<<"'";
	if(record[i].visittime==0){
	tempsql<<",0";
	 }else{ 
	tempsql<<","<<std::to_string(record[i].visittime);
	}
	if(record[i].dateid==0){
	tempsql<<",0";
	 }else{ 
	tempsql<<","<<std::to_string(record[i].dateid);
	}
	tempsql<<",'"<<stringaddslash(record[i].useragent)<<"'";
	tempsql<<",'"<<stringaddslash(record[i].referer)<<"'";
	tempsql<<",'"<<stringaddslash(record[i].cururl)<<"'";
	tempsql<<",'"<<stringaddslash(record[i].keywords)<<"'";
	tempsql<<",'"<<stringaddslash(record[i].hostname)<<"'";
	tempsql<<",'"<<stringaddslash(record[i].hostsource)<<"'";
	tempsql<<",'"<<stringaddslash(record[i].derefererurl)<<"'";
	tempsql<<",'"<<stringaddslash(record[i].deurl)<<"'";
	tempsql<<")";
	 }
	 tempsql<<" as new ON DUPLICATE KEY UPDATE ";

     
        std::string keyname;
        unsigned char jj=0;
        j=0;
        if(field.size()>0){
        for(;jj<field.size();jj++){
            if(field[jj]==','){
                if(findcolpos(keyname)<255)
                {
                    if(j>0)
                    {
                        tempsql<<",";
                    }
                    tempsql<<keyname;
                    tempsql<<"=new.";
                    tempsql<<keyname;
                }
                continue;   
            }
            if(field[jj]==0x20){
                continue;   
            }
            keyname.push_back(field[jj]);

        }  
        if(keyname.size()>0){
            if(findcolpos(keyname)<255)
            {
                if(j>0)
                {
                    tempsql<<",";
                }
                tempsql<<keyname;
                tempsql<<"=new.";
                tempsql<<keyname;
                
            }
        }

    } 
 
 return tempsql.str();
}

   std::vector<std::string> data_toarray(std::string_view field=""){
        std::vector<std::string> temparray;
        std::string keyname;
        unsigned char jj=0;
        std::vector<unsigned char> keypos;
        if(field.size()>1){
            for(;jj<field.size();jj++){
                if(field[jj]==','){
                    if(findcolpos(keyname)<255)
                    {
                        keypos.emplace_back(findcolpos(keyname)); 
                    }
                    keyname.clear();
                    continue;   
                }
                if(field[jj]==0x20){

                    continue;   
                }
                keyname.push_back(field[jj]);

            }  
            if(keyname.size()>0){
                if(findcolpos(keyname)<255)
                {
                    keypos.emplace_back(findcolpos(keyname)); 
                }
                keyname.clear();
            }
        }else{
            for(jj=0;jj<sitelog_info::col_names.size();jj++){
                keypos.emplace_back(jj); 
            }
        }
               
            for(jj=0;jj<keypos.size();jj++){
                switch(keypos[jj]){
         case 0:
if(data.logid==0){
	temparray.push_back("0");
 }else{ 
	temparray.push_back(std::to_string(data.logid));
}
 break;
 case 1:
if(data.userid==0){
	temparray.push_back("0");
 }else{ 
	temparray.push_back(std::to_string(data.userid));
}
 break;
 case 2:
if(data.memberid==0){
	temparray.push_back("0");
 }else{ 
	temparray.push_back(std::to_string(data.memberid));
}
 break;
 case 3:
if(data.ipport==0){
	temparray.push_back("0");
 }else{ 
	temparray.push_back(std::to_string(data.ipport));
}
 break;
 case 4:
if(data.httpv==0){
	temparray.push_back("0");
 }else{ 
	temparray.push_back(std::to_string(data.httpv));
}
 break;
 case 5:
if(data.seqnum==0){
	temparray.push_back("0");
 }else{ 
	temparray.push_back(std::to_string(data.seqnum));
}
 break;
 case 6:
	temparray.push_back(data.ipaddress);
 break;
 case 7:
if(data.visittime==0){
	temparray.push_back("0");
 }else{ 
	temparray.push_back(std::to_string(data.visittime));
}
 break;
 case 8:
if(data.dateid==0){
	temparray.push_back("0");
 }else{ 
	temparray.push_back(std::to_string(data.dateid));
}
 break;
 case 9:
	temparray.push_back(data.useragent);
 break;
 case 10:
	temparray.push_back(data.referer);
 break;
 case 11:
	temparray.push_back(data.cururl);
 break;
 case 12:
	temparray.push_back(data.keywords);
 break;
 case 13:
	temparray.push_back(data.hostname);
 break;
 case 14:
	temparray.push_back(data.hostsource);
 break;
 case 15:
	temparray.push_back(data.derefererurl);
 break;
 case 16:
	temparray.push_back(data.deurl);
 break;

                             default:
                                ;
                     }
                 }   
   
     return temparray;             
   }   
   
   std::map<std::string,std::string> data_tomap(std::string_view field=""){
       std::map<std::string,std::string> tempsql;
        std::string keyname;
        unsigned char jj=0;
        std::vector<unsigned char> keypos;
        if(field.size()>1){
        for(;jj<field.size();jj++){
            if(field[jj]==','){
                if(findcolpos(keyname)<255)
                {
                    keypos.emplace_back(findcolpos(keyname)); 
                }
                keyname.clear();
                continue;   
            }
            if(field[jj]==0x20){

                continue;   
            }
            keyname.push_back(field[jj]);

        }  
        if(keyname.size()>0){
            if(findcolpos(keyname)<255)
            {
                keypos.emplace_back(findcolpos(keyname)); 
            }
            keyname.clear();
        }
        }else{
            for(jj=0;jj<sitelog_info::col_names.size();jj++){
                keypos.emplace_back(jj); 
            }
        }
    
        for(jj=0;jj<keypos.size();jj++){
            switch(keypos[jj]){
         case 0:
if(data.logid==0){
	tempsql.insert({"logid","0"});
 }else{ 
	tempsql.insert({"logid",std::to_string(data.logid)});
}
 break;
 case 1:
if(data.userid==0){
	tempsql.insert({"userid","0"});
 }else{ 
	tempsql.insert({"userid",std::to_string(data.userid)});
}
 break;
 case 2:
if(data.memberid==0){
	tempsql.insert({"memberid","0"});
 }else{ 
	tempsql.insert({"memberid",std::to_string(data.memberid)});
}
 break;
 case 3:
if(data.ipport==0){
	tempsql.insert({"ipport","0"});
 }else{ 
	tempsql.insert({"ipport",std::to_string(data.ipport)});
}
 break;
 case 4:
if(data.httpv==0){
	tempsql.insert({"httpv","0"});
 }else{ 
	tempsql.insert({"httpv",std::to_string(data.httpv)});
}
 break;
 case 5:
if(data.seqnum==0){
	tempsql.insert({"seqnum","0"});
 }else{ 
	tempsql.insert({"seqnum",std::to_string(data.seqnum)});
}
 break;
 case 6:
	tempsql.insert({"ipaddress",data.ipaddress});
 break;
 case 7:
if(data.visittime==0){
	tempsql.insert({"visittime","0"});
 }else{ 
	tempsql.insert({"visittime",std::to_string(data.visittime)});
}
 break;
 case 8:
if(data.dateid==0){
	tempsql.insert({"dateid","0"});
 }else{ 
	tempsql.insert({"dateid",std::to_string(data.dateid)});
}
 break;
 case 9:
	tempsql.insert({"useragent",data.useragent});
 break;
 case 10:
	tempsql.insert({"referer",data.referer});
 break;
 case 11:
	tempsql.insert({"cururl",data.cururl});
 break;
 case 12:
	tempsql.insert({"keywords",data.keywords});
 break;
 case 13:
	tempsql.insert({"hostname",data.hostname});
 break;
 case 14:
	tempsql.insert({"hostsource",data.hostsource});
 break;
 case 15:
	tempsql.insert({"derefererurl",data.derefererurl});
 break;
 case 16:
	tempsql.insert({"deurl",data.deurl});
 break;

                             default:
                                ;
                     }
                 }   
    
     return tempsql;             
   }   
   
   std::string data_tojson(){
       std::ostringstream tempsql;

        tempsql<<"{";
if(data.logid==0){
	tempsql<<"\"logid\":0";
 }else{ 
	tempsql<<"\"logid\":"<<std::to_string(data.logid);
}
if(data.userid==0){
	tempsql<<",\"userid\":0";
 }else{ 
	tempsql<<",\"userid\":"<<std::to_string(data.userid);
}
if(data.memberid==0){
	tempsql<<",\"memberid\":0";
 }else{ 
	tempsql<<",\"memberid\":"<<std::to_string(data.memberid);
}
if(data.ipport==0){
	tempsql<<",\"ipport\":0";
 }else{ 
	tempsql<<",\"ipport\":"<<std::to_string(data.ipport);
}
if(data.httpv==0){
	tempsql<<",\"httpv\":0";
 }else{ 
	tempsql<<",\"httpv\":"<<std::to_string(data.httpv);
}
if(data.seqnum==0){
	tempsql<<",\"seqnum\":0";
 }else{ 
	tempsql<<",\"seqnum\":"<<std::to_string(data.seqnum);
}
tempsql<<",\"ipaddress\":\""<<http::utf8_to_jsonstring(data.ipaddress);
tempsql<<"\"";
if(data.visittime==0){
	tempsql<<",\"visittime\":0";
 }else{ 
	tempsql<<",\"visittime\":"<<std::to_string(data.visittime);
}
if(data.dateid==0){
	tempsql<<",\"dateid\":0";
 }else{ 
	tempsql<<",\"dateid\":"<<std::to_string(data.dateid);
}
tempsql<<",\"useragent\":\""<<http::utf8_to_jsonstring(data.useragent);
tempsql<<"\"";
tempsql<<",\"referer\":\""<<http::utf8_to_jsonstring(data.referer);
tempsql<<"\"";
tempsql<<",\"cururl\":\""<<http::utf8_to_jsonstring(data.cururl);
tempsql<<"\"";
tempsql<<",\"keywords\":\""<<http::utf8_to_jsonstring(data.keywords);
tempsql<<"\"";
tempsql<<",\"hostname\":\""<<http::utf8_to_jsonstring(data.hostname);
tempsql<<"\"";
tempsql<<",\"hostsource\":\""<<http::utf8_to_jsonstring(data.hostsource);
tempsql<<"\"";
tempsql<<",\"derefererurl\":\""<<http::utf8_to_jsonstring(data.derefererurl);
tempsql<<"\"";
tempsql<<",\"deurl\":\""<<http::utf8_to_jsonstring(data.deurl);
tempsql<<"\"";
tempsql<<"}";

     
     return tempsql.str();             
   }   
   
   std::string data_tojson(std::string field){
        std::ostringstream tempsql;
        std::string keyname;
        unsigned char jj=0;
        std::vector<unsigned char> keypos;
        if(field.size()>0){
        for(;jj<field.size();jj++){
            if(field[jj]==','){
                if(findcolpos(keyname)<255)
                {
                    keypos.emplace_back(findcolpos(keyname)); 
                }
                keyname.clear();
                continue;   
            }
            if(field[jj]==0x20){

                continue;   
            }
            keyname.push_back(field[jj]);

        }  
        if(keyname.size()>0){
            if(findcolpos(keyname)<255)
            {
                keypos.emplace_back(findcolpos(keyname)); 
            }
            keyname.clear();
        }
        }else{
            for(jj=0;jj<sitelog_info::col_names.size();jj++){
                keypos.emplace_back(jj); 
            }
        }
        tempsql<<"{";
        for(jj=0;jj<keypos.size();jj++){
            switch(keypos[jj]){
         case 0:
 if(jj>0){ tempsql<<","; } 
if(data.logid==0){
	tempsql<<"\"logid\":0";
 }else{ 
	tempsql<<"\"logid\":"<<std::to_string(data.logid);
}
 break;
 case 1:
 if(jj>0){ tempsql<<","; } 
if(data.userid==0){
	tempsql<<"\"userid\":0";
 }else{ 
	tempsql<<"\"userid\":"<<std::to_string(data.userid);
}
 break;
 case 2:
 if(jj>0){ tempsql<<","; } 
if(data.memberid==0){
	tempsql<<"\"memberid\":0";
 }else{ 
	tempsql<<"\"memberid\":"<<std::to_string(data.memberid);
}
 break;
 case 3:
 if(jj>0){ tempsql<<","; } 
if(data.ipport==0){
	tempsql<<"\"ipport\":0";
 }else{ 
	tempsql<<"\"ipport\":"<<std::to_string(data.ipport);
}
 break;
 case 4:
 if(jj>0){ tempsql<<","; } 
if(data.httpv==0){
	tempsql<<"\"httpv\":0";
 }else{ 
	tempsql<<"\"httpv\":"<<std::to_string(data.httpv);
}
 break;
 case 5:
 if(jj>0){ tempsql<<","; } 
if(data.seqnum==0){
	tempsql<<"\"seqnum\":0";
 }else{ 
	tempsql<<"\"seqnum\":"<<std::to_string(data.seqnum);
}
 break;
 case 6:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"ipaddress\":\""<<http::utf8_to_jsonstring(data.ipaddress)<<"\"";
 break;
 case 7:
 if(jj>0){ tempsql<<","; } 
if(data.visittime==0){
	tempsql<<"\"visittime\":0";
 }else{ 
	tempsql<<"\"visittime\":"<<std::to_string(data.visittime);
}
 break;
 case 8:
 if(jj>0){ tempsql<<","; } 
if(data.dateid==0){
	tempsql<<"\"dateid\":0";
 }else{ 
	tempsql<<"\"dateid\":"<<std::to_string(data.dateid);
}
 break;
 case 9:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"useragent\":\""<<http::utf8_to_jsonstring(data.useragent)<<"\"";
 break;
 case 10:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"referer\":\""<<http::utf8_to_jsonstring(data.referer)<<"\"";
 break;
 case 11:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"cururl\":\""<<http::utf8_to_jsonstring(data.cururl)<<"\"";
 break;
 case 12:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"keywords\":\""<<http::utf8_to_jsonstring(data.keywords)<<"\"";
 break;
 case 13:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"hostname\":\""<<http::utf8_to_jsonstring(data.hostname)<<"\"";
 break;
 case 14:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"hostsource\":\""<<http::utf8_to_jsonstring(data.hostsource)<<"\"";
 break;
 case 15:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"derefererurl\":\""<<http::utf8_to_jsonstring(data.derefererurl)<<"\"";
 break;
 case 16:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"deurl\":\""<<http::utf8_to_jsonstring(data.deurl)<<"\"";
 break;

                             default:
                                ;
                     }
                 }   
      tempsql<<"}";  
     return tempsql.str();             
   }   
   
    void from_json(const std::string &json_content)
   {
        record.clear();
        sitelog_info::meta metatemp; 
        data = metatemp;
        unsigned int json_offset=0;
        bool isarray=false;
        for(;json_offset<json_content.size();json_offset++)
        {
            if(json_content[json_offset]=='{')
            {
                break;
            }
            if(json_content[json_offset]=='[')
            {
                isarray=true;
                break;
            }
        }
        if(isarray)
        {
            json_offset+=1; 
            std::string json_key_name,json_value_name; 
            for(;json_offset<json_content.size();json_offset++)
            {
                if(json_content[json_offset]!='{')
                {
                    continue;
                }
                if(record.size()>0)
                {
                    data = metatemp;
                }
                json_offset++;
                if(json_offset >= json_content.size())
                {
                    break;
                }
                for(;json_offset<json_content.size();json_offset++)
                {
    
                            if(json_content[json_offset]==0x20||json_content[json_offset]==0x0A||json_content[json_offset]==0x0D||json_content[json_offset]=='\t')
                            {
                                continue;
                            }
                            else
                            {
                                if(json_content[json_offset]==0x22)
                                {
                                    unsigned int temp_offset=json_offset;
                                    json_key_name=http::jsonstring_to_utf8(&json_content[json_offset],json_content.size()-json_offset,temp_offset);
                                    json_offset=temp_offset;
                                    if(json_content[json_offset]==0x22)
                                    {
                                        json_offset+=1;
                                    }
                                    for(;json_offset<json_content.size();json_offset++)
                                    {
                                    
                                        if(json_content[json_offset]==0x20||json_content[json_offset]==0x0A||json_content[json_offset]==0x0D||json_content[json_offset]=='\t')
                                        {
                                            continue;
                                        }
                                        break;
                                    }       
                                    if(json_offset < json_content.size() && json_content[json_offset]!=':')
                                    {
                                        break;
                                    }
                                    json_offset+=1;
                                    for(;json_offset<json_content.size();json_offset++)
                                    {
                                        if(json_content[json_offset]==0x20||json_content[json_offset]==0x0A||json_content[json_offset]==0x0D||json_content[json_offset]=='\t')
                                        {
                                            continue;
                                        }
                                        break;
                                    } 
                                    
                                    if(json_offset>=json_content.size())
                                    {
                                        break;
                                    }
                                    json_value_name.clear();
                                    bool json_value_skipped=false;
                                    if(json_content[json_offset]==0x22)
                                    {
                                        
                                        temp_offset=json_offset;
                                        json_value_name=http::jsonstring_to_utf8(&json_content[json_offset],json_content.size()-json_offset,temp_offset);
                                        json_offset=temp_offset;
                                        if(json_content[json_offset]==0x22)
                                        {
                                            json_offset+=1;
                                        }
                                    }
                                    else
                                    {
                                        if(json_content[json_offset]=='{'||json_content[json_offset]==']')
                                        {
                                            json_value_skipped=true;
                                        }
                                        else
                                        {
                                            for(;json_offset<json_content.size();json_offset++)
                                            {
                                                if(json_content[json_offset]==0x5D||json_content[json_offset]==0x7D||json_content[json_offset]==0x22||json_content[json_offset]==0x2C||json_content[json_offset]==0x20||json_content[json_offset]==0x0A||json_content[json_offset]==0x0D||json_content[json_offset]=='\t')
                                                {
                                                    if(json_content[json_offset]==0x7D)
                                                    {
                                                        json_offset-=1;
                                                    } 
                                                    break;
                                                }
                                                json_value_name.push_back(json_content[json_offset]);
                                            }   
                                        }
                                    }
                                    //////////////////////////
                                    if(!json_value_skipped)
                                    {
                                        set_val(json_key_name,json_value_name);
                                    }
                                    continue;
                                }
                                else
                                {
                                    break;
                                }
                            }
    
                }
                record.emplace_back(data);

            }
        }
        else
        {
           if(json_content[json_offset]=='{')
            {
                json_offset+=1; 
                std::string json_key_name,json_value_name; 
                 
                for(;json_offset<json_content.size();json_offset++)
                {
                        if(json_content[json_offset]==0x20||json_content[json_offset]==0x0A||json_content[json_offset]==0x0D||json_content[json_offset]=='\t')
                        {
                            continue;
                        }
                        else
                        {
                            if(json_content[json_offset]==0x22)
                            {
                                 unsigned int temp_offset=json_offset;
                                 json_key_name=http::jsonstring_to_utf8(&json_content[json_offset],json_content.size()-json_offset,temp_offset);
                                 json_offset=temp_offset;
                                 if(json_content[json_offset]==0x22)
                                 {
                                    json_offset+=1;
                                 }
                                for(;json_offset<json_content.size();json_offset++)
                                {
                                    if(json_content[json_offset]==0x20||json_content[json_offset]==0x0A||json_content[json_offset]==0x0D||json_content[json_offset]=='\t')
                                    {
                                        continue;
                                    }
                                    break;
                                }       
                                if(json_content[json_offset]!=':')
                                {
                                    break;
                                }
                                json_offset+=1;
                                for(;json_offset<json_content.size();json_offset++)
                                {
                                    if(json_content[json_offset]==0x20||json_content[json_offset]==0x0A||json_content[json_offset]==0x0D||json_content[json_offset]=='\t')
                                    {
                                        continue;
                                    }
                                    break;
                                } 
                                
                                if(json_offset >= json_content.size())
                                {
                                    break;
                                }
                                json_value_name.clear();
                                bool json_value_skipped=false;
                                if(json_content[json_offset]==0x22)
                                {
                                    temp_offset=json_offset;
                                    json_value_name=http::jsonstring_to_utf8(&json_content[json_offset],json_content.size()-json_offset,temp_offset);
                                    json_offset=temp_offset;
                                    if(json_content[json_offset]==0x22)
                                    {
                                        json_offset+=1;
                                    }
                                }
                                else
                                {
                                    if(json_content[json_offset]=='{'||json_content[json_offset]==']')
                                    {
                                        json_value_skipped=true;
                                    }
                                    else
                                    {
                                        for(;json_offset<json_content.size();json_offset++)
                                        {
                                            if(json_content[json_offset]==0x5D||json_content[json_offset]==0x7D||json_content[json_offset]==0x22||json_content[json_offset]==0x2C||json_content[json_offset]==0x20||json_content[json_offset]==0x0A||json_content[json_offset]==0x0D||json_content[json_offset]=='\t')
                                            {
                                               if(json_content[json_offset]==0x7D)
                                               {
                                                   json_offset-=1;
                                               } 
                                               break;
                                            }
                                            json_value_name.push_back(json_content[json_offset]);
                                        }   
                                    }
                                }
                                //////////////////////////
                                if(!json_value_skipped)
                                {
                                    set_val(json_key_name,json_value_name);
                                }
                                continue;
                            }
                            else
                            {
                                break;
                            }
                        }
 
                }
                if(isarray)
                {
                    record.emplace_back(data);
                }
            }
        }
    }
    
    void set_val(const std::string& set_key_name,const std::string& set_value_name)
    {
        switch(findcolpos(set_key_name))
        {
    
		case 0:
		  http::json_set_val(data.logid,set_value_name);
		 break;
		
		case 1:
		  http::json_set_val(data.userid,set_value_name);
		 break;
		
		case 2:
		  http::json_set_val(data.memberid,set_value_name);
		 break;
		
		case 3:
		  http::json_set_val(data.ipport,set_value_name);
		 break;
		
		case 4:
		  http::json_set_val(data.httpv,set_value_name);
		 break;
		
		case 5:
		  http::json_set_val(data.seqnum,set_value_name);
		 break;
		
		case 6:
		  http::json_set_val(data.ipaddress,set_value_name);
		 break;
		
		case 7:
		  http::json_set_val(data.visittime,set_value_name);
		 break;
		
		case 8:
		  http::json_set_val(data.dateid,set_value_name);
		 break;
		
		case 9:
		  http::json_set_val(data.useragent,set_value_name);
		 break;
		
		case 10:
		  http::json_set_val(data.referer,set_value_name);
		 break;
		
		case 11:
		  http::json_set_val(data.cururl,set_value_name);
		 break;
		
		case 12:
		  http::json_set_val(data.keywords,set_value_name);
		 break;
		
		case 13:
		  http::json_set_val(data.hostname,set_value_name);
		 break;
		
		case 14:
		  http::json_set_val(data.hostsource,set_value_name);
		 break;
		
		case 15:
		  http::json_set_val(data.derefererurl,set_value_name);
		 break;
		
		case 16:
		  http::json_set_val(data.deurl,set_value_name);
		 break;
		
		default:
		 { }
			


        }
   } 
    
   std::string to_json(std::string_view field=""){
    std::ostringstream tempsql;
    std::string keyname;
    unsigned char jj=0;
    std::vector<unsigned char> keypos;
    if(field.size()>0){
        for(;jj<field.size();jj++){
            if(field[jj]==','){
                if(findcolpos(keyname)<255)
                {
                    keypos.emplace_back(findcolpos(keyname)); 
                }
                keyname.clear();
                continue;   
            }
            if(field[jj]==0x20){

                continue;   
            }
            keyname.push_back(field[jj]);

        }  
        if(keyname.size()>0){
            if(findcolpos(keyname)<255)
            {
                keypos.emplace_back(findcolpos(keyname)); 
            }
            keyname.clear();
        }
    }else{
        for(jj=0;jj<sitelog_info::col_names.size();jj++){
            keypos.emplace_back(jj); 
        }
    }
    tempsql<<"[";
    for(size_t n=0;n<record.size();n++){
        if(n>0){
            tempsql<<",{";
        }else{
            tempsql<<"{";
        }  
    
        for(jj=0;jj<keypos.size();jj++){
            switch(keypos[jj]){
         case 0:
 if(jj>0){ tempsql<<","; } 
if(record[n].logid==0){
	tempsql<<"\"logid\":0";
 }else{ 
	tempsql<<"\"logid\":"<<std::to_string(record[n].logid);
}
 break;
 case 1:
 if(jj>0){ tempsql<<","; } 
if(record[n].userid==0){
	tempsql<<"\"userid\":0";
 }else{ 
	tempsql<<"\"userid\":"<<std::to_string(record[n].userid);
}
 break;
 case 2:
 if(jj>0){ tempsql<<","; } 
if(record[n].memberid==0){
	tempsql<<"\"memberid\":0";
 }else{ 
	tempsql<<"\"memberid\":"<<std::to_string(record[n].memberid);
}
 break;
 case 3:
 if(jj>0){ tempsql<<","; } 
if(record[n].ipport==0){
	tempsql<<"\"ipport\":0";
 }else{ 
	tempsql<<"\"ipport\":"<<std::to_string(record[n].ipport);
}
 break;
 case 4:
 if(jj>0){ tempsql<<","; } 
if(record[n].httpv==0){
	tempsql<<"\"httpv\":0";
 }else{ 
	tempsql<<"\"httpv\":"<<std::to_string(record[n].httpv);
}
 break;
 case 5:
 if(jj>0){ tempsql<<","; } 
if(record[n].seqnum==0){
	tempsql<<"\"seqnum\":0";
 }else{ 
	tempsql<<"\"seqnum\":"<<std::to_string(record[n].seqnum);
}
 break;
 case 6:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"ipaddress\":\""<<http::utf8_to_jsonstring(record[n].ipaddress)<<"\"";
 break;
 case 7:
 if(jj>0){ tempsql<<","; } 
if(record[n].visittime==0){
	tempsql<<"\"visittime\":0";
 }else{ 
	tempsql<<"\"visittime\":"<<std::to_string(record[n].visittime);
}
 break;
 case 8:
 if(jj>0){ tempsql<<","; } 
if(record[n].dateid==0){
	tempsql<<"\"dateid\":0";
 }else{ 
	tempsql<<"\"dateid\":"<<std::to_string(record[n].dateid);
}
 break;
 case 9:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"useragent\":\""<<http::utf8_to_jsonstring(record[n].useragent)<<"\"";
 break;
 case 10:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"referer\":\""<<http::utf8_to_jsonstring(record[n].referer)<<"\"";
 break;
 case 11:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"cururl\":\""<<http::utf8_to_jsonstring(record[n].cururl)<<"\"";
 break;
 case 12:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"keywords\":\""<<http::utf8_to_jsonstring(record[n].keywords)<<"\"";
 break;
 case 13:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"hostname\":\""<<http::utf8_to_jsonstring(record[n].hostname)<<"\"";
 break;
 case 14:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"hostsource\":\""<<http::utf8_to_jsonstring(record[n].hostsource)<<"\"";
 break;
 case 15:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"derefererurl\":\""<<http::utf8_to_jsonstring(record[n].derefererurl)<<"\"";
 break;
 case 16:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"deurl\":\""<<http::utf8_to_jsonstring(record[n].deurl)<<"\"";
 break;

                             default:
                                ;
                     }
                 }   
      tempsql<<"}";  
            }
      tempsql<<"]";
     return tempsql.str();             
   }   
   
   std::string to_json(std::function<bool(std::string&,sitelog_info::meta&)> func,std::string_view field=""){
       std::ostringstream tempsql;
        std::string keyname;
        unsigned char jj=0;
        std::vector<unsigned char> keypos;
        if(field.size()>0){
            for(;jj<field.size();jj++){
                if(field[jj]==','){
                    if(findcolpos(keyname)<255)
                    {
                        keypos.emplace_back(findcolpos(keyname)); 
                    }
                    keyname.clear();
                    continue;   
                }
                if(field[jj]==0x20){

                    continue;   
                }
                keyname.push_back(field[jj]);

            }  
            if(keyname.size()>0){
                if(findcolpos(keyname)<255)
                {
                    keypos.emplace_back(findcolpos(keyname)); 
                }
                keyname.clear();
            }
        }else{
            for(jj=0;jj<sitelog_info::col_names.size();jj++){
                keypos.emplace_back(jj); 
            }
        }
        tempsql<<"[";
        for(size_t n=0;n<record.size();n++){
            keyname.clear();
            if(func(keyname,record[n])){ 
                if(n>0){
                    tempsql<<",{";
                }else{
                    tempsql<<"{";
                } 
                tempsql<<keyname;
            }else{
            continue;
            } 
        
        for(jj=0;jj<keypos.size();jj++){
            
            switch(keypos[jj]){
         case 0:
 if(jj>0){ tempsql<<","; } 
if(record[n].logid==0){
	tempsql<<"\"logid\":0";
 }else{ 
	tempsql<<"\"logid\":"<<std::to_string(record[n].logid);
}
 break;
 case 1:
 if(jj>0){ tempsql<<","; } 
if(record[n].userid==0){
	tempsql<<"\"userid\":0";
 }else{ 
	tempsql<<"\"userid\":"<<std::to_string(record[n].userid);
}
 break;
 case 2:
 if(jj>0){ tempsql<<","; } 
if(record[n].memberid==0){
	tempsql<<"\"memberid\":0";
 }else{ 
	tempsql<<"\"memberid\":"<<std::to_string(record[n].memberid);
}
 break;
 case 3:
 if(jj>0){ tempsql<<","; } 
if(record[n].ipport==0){
	tempsql<<"\"ipport\":0";
 }else{ 
	tempsql<<"\"ipport\":"<<std::to_string(record[n].ipport);
}
 break;
 case 4:
 if(jj>0){ tempsql<<","; } 
if(record[n].httpv==0){
	tempsql<<"\"httpv\":0";
 }else{ 
	tempsql<<"\"httpv\":"<<std::to_string(record[n].httpv);
}
 break;
 case 5:
 if(jj>0){ tempsql<<","; } 
if(record[n].seqnum==0){
	tempsql<<"\"seqnum\":0";
 }else{ 
	tempsql<<"\"seqnum\":"<<std::to_string(record[n].seqnum);
}
 break;
 case 6:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"ipaddress\":\""<<http::utf8_to_jsonstring(record[n].ipaddress)<<"\"";
 break;
 case 7:
 if(jj>0){ tempsql<<","; } 
if(record[n].visittime==0){
	tempsql<<"\"visittime\":0";
 }else{ 
	tempsql<<"\"visittime\":"<<std::to_string(record[n].visittime);
}
 break;
 case 8:
 if(jj>0){ tempsql<<","; } 
if(record[n].dateid==0){
	tempsql<<"\"dateid\":0";
 }else{ 
	tempsql<<"\"dateid\":"<<std::to_string(record[n].dateid);
}
 break;
 case 9:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"useragent\":\""<<http::utf8_to_jsonstring(record[n].useragent)<<"\"";
 break;
 case 10:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"referer\":\""<<http::utf8_to_jsonstring(record[n].referer)<<"\"";
 break;
 case 11:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"cururl\":\""<<http::utf8_to_jsonstring(record[n].cururl)<<"\"";
 break;
 case 12:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"keywords\":\""<<http::utf8_to_jsonstring(record[n].keywords)<<"\"";
 break;
 case 13:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"hostname\":\""<<http::utf8_to_jsonstring(record[n].hostname)<<"\"";
 break;
 case 14:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"hostsource\":\""<<http::utf8_to_jsonstring(record[n].hostsource)<<"\"";
 break;
 case 15:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"derefererurl\":\""<<http::utf8_to_jsonstring(record[n].derefererurl)<<"\"";
 break;
 case 16:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"deurl\":\""<<http::utf8_to_jsonstring(record[n].deurl)<<"\"";
 break;

                             default:
                                ;
                     }
                 }   
      tempsql<<"}";  
            }
      tempsql<<"]";
     return tempsql.str();             
   }   
   long long getPK(){  return data.logid; } 
 void setPK(long long val){  data.logid=val;} 
 unsigned  int  getLogid(){  return data.logid; } 
 void setLogid( unsigned  int  val){  data.logid=val;} 

 unsigned  int  getUserid(){  return data.userid; } 
 void setUserid( unsigned  int  val){  data.userid=val;
		 set_dirty(1);  }

 unsigned  int  getMemberid(){  return data.memberid; } 
 void setMemberid( unsigned  int  val){  data.memberid=val;
		 set_dirty(2);  }

 unsigned  int  getIpport(){  return data.ipport; } 
 void setIpport( unsigned  int  val){  data.ipport=val;
		 set_dirty(3);  }

 unsigned  char  getHttpv(){  return data.httpv; } 
 void setHttpv( unsigned  char  val){  data.httpv=val;
		 set_dirty(4);  }

 unsigned  int  getSeqnum(){  return data.seqnum; } 
 void setSeqnum( unsigned  int  val){  data.seqnum=val;
		 set_dirty(5);  }

 std::string  getIpaddress(){  return data.ipaddress; } 
 std::string & getRefIpaddress(){  return std::ref(data.ipaddress); } 
 void setIpaddress( std::string  &val){  data.ipaddress=val;
		 set_dirty(6);  }
 void setIpaddress(std::string_view val){  data.ipaddress=val;
		 set_dirty(6);  }

 unsigned  int  getVisittime(){  return data.visittime; } 
 void setVisittime( unsigned  int  val){  data.visittime=val;
		 set_dirty(7);  }

 unsigned  int  getDateid(){  return data.dateid; } 
 void setDateid( unsigned  int  val){  data.dateid=val;
		 set_dirty(8);  }

 std::string  getUseragent(){  return data.useragent; } 
 std::string & getRefUseragent(){  return std::ref(data.useragent); } 
 void setUseragent( std::string  &val){  data.useragent=val;
		 set_dirty(9);  }
 void setUseragent(std::string_view val){  data.useragent=val;
		 set_dirty(9);  }

 std::string  getReferer(){  return data.referer; } 
 std::string & getRefReferer(){  return std::ref(data.referer); } 
 void setReferer( std::string  &val){  data.referer=val;
		 set_dirty(10);  }
 void setReferer(std::string_view val){  data.referer=val;
		 set_dirty(10);  }

 std::string  getCururl(){  return data.cururl; } 
 std::string & getRefCururl(){  return std::ref(data.cururl); } 
 void setCururl( std::string  &val){  data.cururl=val;
		 set_dirty(11);  }
 void setCururl(std::string_view val){  data.cururl=val;
		 set_dirty(11);  }

 std::string  getKeywords(){  return data.keywords; } 
 std::string & getRefKeywords(){  return std::ref(data.keywords); } 
 void setKeywords( std::string  &val){  data.keywords=val;
		 set_dirty(12);  }
 void setKeywords(std::string_view val){  data.keywords=val;
		 set_dirty(12);  }

 std::string  getHostname(){  return data.hostname; } 
 std::string & getRefHostname(){  return std::ref(data.hostname); } 
 void setHostname( std::string  &val){  data.hostname=val;
		 set_dirty(13);  }
 void setHostname(std::string_view val){  data.hostname=val;
		 set_dirty(13);  }

 std::string  getHostsource(){  return data.hostsource; } 
 std::string & getRefHostsource(){  return std::ref(data.hostsource); } 
 void setHostsource( std::string  &val){  data.hostsource=val;
		 set_dirty(14);  }
 void setHostsource(std::string_view val){  data.hostsource=val;
		 set_dirty(14);  }

 std::string  getDerefererurl(){  return data.derefererurl; } 
 std::string & getRefDerefererurl(){  return std::ref(data.derefererurl); } 
 void setDerefererurl( std::string  &val){  data.derefererurl=val;
		 set_dirty(15);  }
 void setDerefererurl(std::string_view val){  data.derefererurl=val;
		 set_dirty(15);  }

 std::string  getDeurl(){  return data.deurl; } 
 std::string & getRefDeurl(){  return std::ref(data.deurl); } 
 void setDeurl( std::string  &val){  data.deurl=val;
		 set_dirty(16);  }
 void setDeurl(std::string_view val){  data.deurl=val;
		 set_dirty(16);  }

sitelog_info::meta getnewData(){
 	 struct sitelog_info::meta newdata;
	 return newdata; 
} 
sitelog_info::meta getData(){
 	 return data; 
} 
std::vector<sitelog_info::meta> getRecord(){
 	 return record; 
} 

   std::string tree_tojson(const std::vector<sitelog_info::meta_tree> &tree_data, std::string_view field=""){
       std::ostringstream tempsql;
        std::string keyname;
        unsigned char jj=0;
        std::vector<unsigned char> keypos;
        if(field.size()>0){
            for(;jj<field.size();jj++){
                if(field[jj]==','){
                    if(findcolpos(keyname)<255)
                    {
                        keypos.emplace_back(findcolpos(keyname)); 
                    }
                    keyname.clear();
                    continue;   
                }
                if(field[jj]==0x20){

                    continue;   
                }
                keyname.push_back(field[jj]);

            }  
            if(keyname.size()>0){
                if(findcolpos(keyname)<255)
                {
                            keypos.emplace_back(findcolpos(keyname)); 
                }
                            keyname.clear();
            }
        }else{
            for(jj=0;jj<sitelog_info::col_names.size();jj++){
                keypos.emplace_back(jj); 
            }
        }
        tempsql<<"[";
        for(size_t n=0;n<tree_data.size();n++){
            if(n>0){
                tempsql<<",{";
            }else{
                tempsql<<"{";
            }  
        
        for(jj=0;jj<keypos.size();jj++){
            switch(keypos[jj]){
         case 0:
 if(jj>0){ tempsql<<","; } 
if(tree_data[n].logid==0){
	tempsql<<"\"logid\":0";
 }else{ 
	tempsql<<"\"logid\":"<<std::to_string(tree_data[n].logid);
}
 break;
 case 1:
 if(jj>0){ tempsql<<","; } 
if(tree_data[n].userid==0){
	tempsql<<"\"userid\":0";
 }else{ 
	tempsql<<"\"userid\":"<<std::to_string(tree_data[n].userid);
}
 break;
 case 2:
 if(jj>0){ tempsql<<","; } 
if(tree_data[n].memberid==0){
	tempsql<<"\"memberid\":0";
 }else{ 
	tempsql<<"\"memberid\":"<<std::to_string(tree_data[n].memberid);
}
 break;
 case 3:
 if(jj>0){ tempsql<<","; } 
if(tree_data[n].ipport==0){
	tempsql<<"\"ipport\":0";
 }else{ 
	tempsql<<"\"ipport\":"<<std::to_string(tree_data[n].ipport);
}
 break;
 case 4:
 if(jj>0){ tempsql<<","; } 
if(tree_data[n].httpv==0){
	tempsql<<"\"httpv\":0";
 }else{ 
	tempsql<<"\"httpv\":"<<std::to_string(tree_data[n].httpv);
}
 break;
 case 5:
 if(jj>0){ tempsql<<","; } 
if(tree_data[n].seqnum==0){
	tempsql<<"\"seqnum\":0";
 }else{ 
	tempsql<<"\"seqnum\":"<<std::to_string(tree_data[n].seqnum);
}
 break;
 case 6:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"ipaddress\":\""<<http::utf8_to_jsonstring(tree_data[n].ipaddress)<<"\"";
 break;
 case 7:
 if(jj>0){ tempsql<<","; } 
if(tree_data[n].visittime==0){
	tempsql<<"\"visittime\":0";
 }else{ 
	tempsql<<"\"visittime\":"<<std::to_string(tree_data[n].visittime);
}
 break;
 case 8:
 if(jj>0){ tempsql<<","; } 
if(tree_data[n].dateid==0){
	tempsql<<"\"dateid\":0";
 }else{ 
	tempsql<<"\"dateid\":"<<std::to_string(tree_data[n].dateid);
}
 break;
 case 9:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"useragent\":\""<<http::utf8_to_jsonstring(tree_data[n].useragent)<<"\"";
 break;
 case 10:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"referer\":\""<<http::utf8_to_jsonstring(tree_data[n].referer)<<"\"";
 break;
 case 11:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"cururl\":\""<<http::utf8_to_jsonstring(tree_data[n].cururl)<<"\"";
 break;
 case 12:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"keywords\":\""<<http::utf8_to_jsonstring(tree_data[n].keywords)<<"\"";
 break;
 case 13:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"hostname\":\""<<http::utf8_to_jsonstring(tree_data[n].hostname)<<"\"";
 break;
 case 14:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"hostsource\":\""<<http::utf8_to_jsonstring(tree_data[n].hostsource)<<"\"";
 break;
 case 15:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"derefererurl\":\""<<http::utf8_to_jsonstring(tree_data[n].derefererurl)<<"\"";
 break;
 case 16:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"deurl\":\""<<http::utf8_to_jsonstring(tree_data[n].deurl)<<"\"";
 break;

                             default:
                                ;
                     }
                 }

        tempsql<<",\"children\":";
         tempsql<<tree_tojson(tree_data[n].children, field);     
      tempsql<<"}";  
            }
      tempsql<<"]";
     return tempsql.str();             
   }   
   
   std::string tree_tojson(const std::vector<sitelog_info::meta_tree> &tree_data,std::function<bool(std::string&,const sitelog_info::meta_tree&)> func,std::string_view field=""){
       std::ostringstream tempsql;
        std::string keyname;
        unsigned char jj=0;
        std::vector<unsigned char> keypos;
        if(field.size()>0){
            for(;jj<field.size();jj++){
                if(field[jj]==','){
                    if(findcolpos(keyname)<255)
                    {
                        keypos.emplace_back(findcolpos(keyname)); 
                    }
                    keyname.clear();
                    continue;   
                }
                if(field[jj]==0x20){

                    continue;   
                }
                keyname.push_back(field[jj]);

            }  
            if(keyname.size()>0){
                if(findcolpos(keyname)<255)
                {
                            keypos.emplace_back(findcolpos(keyname)); 
                }
                            keyname.clear();
            }
        }else{
            for(jj=0;jj<sitelog_info::col_names.size();jj++){
                keypos.emplace_back(jj); 
            }
        }
    tempsql<<"[";
    for(size_t n=0;n<tree_data.size();n++){
        keyname.clear();
        if(func(keyname,tree_data[n])){ 
                if(n>0){
                    tempsql<<",{";
                }else{
                    tempsql<<"{";
                } 
                tempsql<<keyname;
        }else{
        continue;
        } 
        
        for(jj=0;jj<keypos.size();jj++){
            
            switch(keypos[jj]){
         case 0:
 if(jj>0){ tempsql<<","; } 
if(tree_data[n].logid==0){
	tempsql<<"\"logid\":0";
 }else{ 
	tempsql<<"\"logid\":"<<std::to_string(tree_data[n].logid);
}
 break;
 case 1:
 if(jj>0){ tempsql<<","; } 
if(tree_data[n].userid==0){
	tempsql<<"\"userid\":0";
 }else{ 
	tempsql<<"\"userid\":"<<std::to_string(tree_data[n].userid);
}
 break;
 case 2:
 if(jj>0){ tempsql<<","; } 
if(tree_data[n].memberid==0){
	tempsql<<"\"memberid\":0";
 }else{ 
	tempsql<<"\"memberid\":"<<std::to_string(tree_data[n].memberid);
}
 break;
 case 3:
 if(jj>0){ tempsql<<","; } 
if(tree_data[n].ipport==0){
	tempsql<<"\"ipport\":0";
 }else{ 
	tempsql<<"\"ipport\":"<<std::to_string(tree_data[n].ipport);
}
 break;
 case 4:
 if(jj>0){ tempsql<<","; } 
if(tree_data[n].httpv==0){
	tempsql<<"\"httpv\":0";
 }else{ 
	tempsql<<"\"httpv\":"<<std::to_string(tree_data[n].httpv);
}
 break;
 case 5:
 if(jj>0){ tempsql<<","; } 
if(tree_data[n].seqnum==0){
	tempsql<<"\"seqnum\":0";
 }else{ 
	tempsql<<"\"seqnum\":"<<std::to_string(tree_data[n].seqnum);
}
 break;
 case 6:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"ipaddress\":\""<<http::utf8_to_jsonstring(tree_data[n].ipaddress)<<"\"";
 break;
 case 7:
 if(jj>0){ tempsql<<","; } 
if(tree_data[n].visittime==0){
	tempsql<<"\"visittime\":0";
 }else{ 
	tempsql<<"\"visittime\":"<<std::to_string(tree_data[n].visittime);
}
 break;
 case 8:
 if(jj>0){ tempsql<<","; } 
if(tree_data[n].dateid==0){
	tempsql<<"\"dateid\":0";
 }else{ 
	tempsql<<"\"dateid\":"<<std::to_string(tree_data[n].dateid);
}
 break;
 case 9:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"useragent\":\""<<http::utf8_to_jsonstring(tree_data[n].useragent)<<"\"";
 break;
 case 10:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"referer\":\""<<http::utf8_to_jsonstring(tree_data[n].referer)<<"\"";
 break;
 case 11:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"cururl\":\""<<http::utf8_to_jsonstring(tree_data[n].cururl)<<"\"";
 break;
 case 12:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"keywords\":\""<<http::utf8_to_jsonstring(tree_data[n].keywords)<<"\"";
 break;
 case 13:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"hostname\":\""<<http::utf8_to_jsonstring(tree_data[n].hostname)<<"\"";
 break;
 case 14:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"hostsource\":\""<<http::utf8_to_jsonstring(tree_data[n].hostsource)<<"\"";
 break;
 case 15:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"derefererurl\":\""<<http::utf8_to_jsonstring(tree_data[n].derefererurl)<<"\"";
 break;
 case 16:
 if(jj>0){ tempsql<<","; } 
tempsql<<"\"deurl\":\""<<http::utf8_to_jsonstring(tree_data[n].deurl)<<"\"";
 break;

                             default:
                                ;
                     }
                 }   
         tempsql<<",\"children\":";
         tempsql<<tree_tojson(tree_data[n].children,func,field);     
      tempsql<<"}";  
            }
      tempsql<<"]";
     return tempsql.str();             
   }   
   
    template<sitelog_info::cols KeyCol, sitelog_info::cols ValCol> 
    auto get_cols()
    {
        using KeyType = decltype(sitelog_info::getField<KeyCol>(std::declval<const sitelog_info::meta&>()));
        using ValType = decltype(sitelog_info::getField<ValCol>(std::declval<const sitelog_info::meta&>()));

        std::map<KeyType, ValType> result;
        for (const auto& iter : record) {
            result.emplace(sitelog_info::getField<KeyCol>(iter), sitelog_info::getField<ValCol>(iter));
        }
 
        return result;
    }
    
    /* 
    get_cols<..,..>([](const auto& key, const auto& value) -> bool {
            return value > 150; 
        })
    */
    template<sitelog_info::cols KeyCol, sitelog_info::cols ValCol, typename Callback> 
    requires std::invocable<Callback, 
            decltype(sitelog_info::getField<KeyCol>(std::declval<const sitelog_info::meta&>())), 
            decltype(sitelog_info::getField<ValCol>(std::declval<const sitelog_info::meta&>()))> &&
            std::convertible_to<
                std::invoke_result_t<Callback&, 
                    decltype(sitelog_info::getField<KeyCol>(std::declval<const sitelog_info::meta&>())), 
                    decltype(sitelog_info::getField<ValCol>(std::declval<const sitelog_info::meta&>()))>, bool>
    auto get_cols(Callback&& callback)
    {
        using KeyType = decltype(sitelog_info::getField<KeyCol>(std::declval<const sitelog_info::meta&>()));
        using ValType = decltype(sitelog_info::getField<ValCol>(std::declval<const sitelog_info::meta&>()));

        std::map<KeyType, ValType> result;
        for (const auto& iter : record) 
        {
            if constexpr (std::is_same_v<std::decay_t<Callback>, std::nullptr_t>) 
            {
                result.emplace(sitelog_info::getField<KeyCol>(iter), sitelog_info::getField<ValCol>(iter));
            } else {
                if (std::forward<Callback>(callback)(sitelog_info::getField<KeyCol>(iter), sitelog_info::getField<ValCol>(iter))) {
                    result.emplace(sitelog_info::getField<KeyCol>(iter), sitelog_info::getField<ValCol>(iter));
                }
            }
        }
 
        return result;
    }
    
    template<sitelog_info::cols KeyCol, sitelog_info::cols ValCol> 
    auto get_cols_vecs()
    {
        using KeyType = decltype(sitelog_info::getField<KeyCol>(std::declval<const sitelog_info::meta&>()));
        using ValType = decltype(sitelog_info::getField<ValCol>(std::declval<const sitelog_info::meta&>()));

        std::vector<std::pair<KeyType, ValType>> result;
        for (const auto& iter : record) {
            result.emplace_back(sitelog_info::getField<KeyCol>(iter), sitelog_info::getField<ValCol>(iter));
        }
 
        return result;
    }
    
    /* 
    get_cols_vecs<..,..>([](const auto& key, const auto& value) -> bool {
            return value > 150; 
        })
    */
    template<sitelog_info::cols KeyCol, sitelog_info::cols ValCol, typename Callback> 
    requires std::invocable<Callback, 
            decltype(sitelog_info::getField<KeyCol>(std::declval<const sitelog_info::meta&>())), 
            decltype(sitelog_info::getField<ValCol>(std::declval<const sitelog_info::meta&>()))> &&
            std::convertible_to<
                std::invoke_result_t<Callback&, 
                    decltype(sitelog_info::getField<KeyCol>(std::declval<const sitelog_info::meta&>())), 
                    decltype(sitelog_info::getField<ValCol>(std::declval<const sitelog_info::meta&>()))>, bool>
    auto get_cols_vecs(Callback&& callback)
    {
        using KeyType = decltype(sitelog_info::getField<KeyCol>(std::declval<const sitelog_info::meta&>()));
        using ValType = decltype(sitelog_info::getField<ValCol>(std::declval<const sitelog_info::meta&>()));

        std::vector<std::pair<KeyType, ValType>> result;
        for (const auto& iter : record) 
        {
            if constexpr (std::is_same_v<std::decay_t<Callback>, std::nullptr_t>) 
            {
                result.emplace_back(sitelog_info::getField<KeyCol>(iter), sitelog_info::getField<ValCol>(iter));
            } else {
                if (std::forward<Callback>(callback)(sitelog_info::getField<KeyCol>(iter), sitelog_info::getField<ValCol>(iter))) {
                    result.emplace_back(sitelog_info::getField<KeyCol>(iter), sitelog_info::getField<ValCol>(iter));
                }
            }
        }
 
        return result;
    }
    
    template<sitelog_info::cols KeyCol>
    auto get_cols_vec()
    {
        using KeyType = decltype(sitelog_info::getField<KeyCol>(std::declval<const sitelog_info::meta&>()));

        std::vector<KeyType> result;
        for (const auto& iter : record) {
            result.emplace_back(sitelog_info::getField<KeyCol>(iter));
        }
 
        return result;
    }
    
    /* 
    get_cols_vec<..,..>([](const auto& value) -> bool {
            return value > 150; 
        })
    */
    template<sitelog_info::cols KeyCol, typename Callback> 
    requires std::invocable<Callback, 
            decltype(sitelog_info::getField<KeyCol>(std::declval<const sitelog_info::meta&>()))> &&
            std::convertible_to<
                std::invoke_result_t<Callback&, 
                    decltype(sitelog_info::getField<KeyCol>(std::declval<const sitelog_info::meta&>()))>, bool>
    auto get_cols_vec(Callback&& callback)
    {
        using KeyType = decltype(sitelog_info::getField<KeyCol>(std::declval<const sitelog_info::meta&>()));
        std::vector<KeyType> result;
        for (const auto& iter : record) 
        {
            if constexpr (std::is_same_v<std::decay_t<Callback>, std::nullptr_t>) 
            {
                result.emplace_back(sitelog_info::getField<KeyCol>(iter));
            } else {
                if (std::forward<Callback>(callback)(sitelog_info::getField<KeyCol>(iter))) {
                    result.emplace_back(sitelog_info::getField<KeyCol>(iter));
                }
            }
        }
 
        return result;
    }
    
    template<sitelog_info::cols Col>
        requires requires(std::ostream& os, decltype(sitelog_info::getField<Col>(std::declval<const sitelog_info::meta&>())) t) {
            { os << t } -> std::same_as<std::ostream&>;
        }
    std::string get_cols_strs() 
    {
        std::ostringstream oss;

        for (const auto& iter : record) {
            oss << "\"";
            oss << sitelog_info::getField<Col>(iter); 
            oss << "\",";
        }
        std::string temp=oss.str();
        if(!temp.empty())
        {
            temp.pop_back();
        }
        return temp;
    }
    
    template<sitelog_info::cols Col>
        requires requires(std::ostream& os, decltype(sitelog_info::getField<Col>(std::declval<const sitelog_info::meta&>())) t) {
            { os << t } -> std::same_as<std::ostream&>;
        }
    std::string get_cols_str() 
    {
        std::ostringstream oss;

        for (const auto& iter : record) {
            oss << sitelog_info::getField<Col>(iter); 
            oss << ",";
        }
        std::string temp=oss.str();
        if(!temp.empty())
        {
            temp.pop_back();
        }
        return temp;
    }
    
  };
    
} 
}
#endif
   