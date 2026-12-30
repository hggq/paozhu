
#ifndef __HTTP_AUTO_REG_CONTROL_HTTPMETHOD_HPP
#define __HTTP_AUTO_REG_CONTROL_HTTPMETHOD_HPP

#if defined(_MSC_VER) && (_MSC_VER >= 1200)
#pragma once
#endif // defined(_MSC_VER) && (_MSC_VER >= 1200)

#include "httppeer.h" 

#include "admin/articles.h"
#include "admin/attachfile.h"
#include "admin/category.h"
#include "admin/hostlog.h"
#include "admin/main.h"
#include "admin/marbrand.h"
#include "admin/marhome.h"
#include "admin/marproduct.h"
#include "admin/menu.h"
#include "admin/sitemap.h"
#include "admin/subjects.h"
#include "admin/topics.h"
#include "apicrudtest.h"
#include "devcors.h"
#include "github/github_bind.h"
#include "github/github_callback.h"
#include "github/github_page.h"
#include "github/github_quickbind.h"
#include "github/github_sync.h"
#include "github/github_unbind.h"
#include "imageapi.h"
#include "oauth/oauth_authorize.h"
#include "oauth/oauth_bearerauth.h"
#include "oauth/oauth_client_add.h"
#include "oauth/oauth_introspect.h"
#include "oauth/oauth_jwks.h"
#include "oauth/oauth_metadata.h"
#include "oauth/oauth_purge.h"
#include "oauth/oauth_revoke.h"
#include "oauth/oauth_token.h"
#include "oauth/oauth_userinfo.h"
#include "oauth_client/oauth_client_demo.h"
#include "rbac/check.h"
#include "rbac/perm.h"
#include "rbac/rbacpage.h"
#include "rbac/role.h"
#include "rbac/sysuser.h"
#include "rbac/userrole.h"
#include "saas.com/test_co_handle.h"
#include "serverwatch.h"
#include "superadmin/rbac/companyperm.h"
#include "superadmin/rbac/rbacperm.h"
#include "superadmin/rbac/rbacrole.h"
#include "superadmin/rbac/rbacuser.h"
#include "superadmin/rbac/rbacuserrole.h"
#include "superadmin/rbac/registerfunc.h"
#include "superadmin/supermain.h"
#include "techempower.h"
#include "test_acme.h"
#include "test_alipay.h"
#include "test_chunked.h"
#include "test_co_handle.h"
#include "test_cols.h"
#include "test_customstruct.h"
#include "test_deepseekapi.h"
#include "test_dir_name.h"
#include "test_echoraw.h"
#include "test_escape_str.h"
#include "test_httppeersend.h"
#include "test_leftjoin.h"
#include "test_maskcode.h"
#include "test_mqtt_client.h"
#include "test_orm.h"
#include "test_ormfk.h"
#include "test_ormprepared.h"
#include "test_parse_ini.h"
#include "test_pg_crud.h"
#include "test_pzexcel.h"
#include "test_pzexcel_p2.h"
#include "test_pzjpg.h"
#include "test_pzpng.h"
#include "test_pzword.h"
#include "test_pzzip.h"
#include "test_redis_bench.h"
#include "test_redis_client.h"
#include "test_redis_types.h"
#include "test_reverse.h"
#include "test_rpc_handle.h"
#include "test_socket_handle.h"
#include "test_sql_commit.h"
#include "test_sql_json.h"
#include "test_sql_query.h"
#include "test_sqlite_crud.h"
#include "test_svgchart.h"
#include "test_webpdf.h"
#include "test_websocket_handle.h"
#include "test_weixin.h"
#include "test_wxpay.h"
#include "test_wxpayv3.h"
#include "testaddclienttask.h"
#include "testcmake.h"
#include "testcommit.h"
#include "testcors.h"
#include "testcowaitclient.h"
#include "testcrud.h"
#include "testdepthprobe.h"
#include "testdownloadauth.h"
#include "testfield_num.h"
#include "testflowstack.h"
#include "testformpost.h"
#include "testhello.h"
#include "testhttpclient.h"
#include "testiocaffinity.h"
#include "testipsearch.h"
#include "testjson.h"
#include "testjsonreflect.h"
#include "testjwt.h"
#include "testmarkdown.h"
#include "testmodelfromjson.h"
#include "testmoney_num.h"
#include "testmysqlinsert.h"
#include "testormcache.h"
#include "testormclient.h"
#include "testpinyin.h"
#include "testpzcache.h"
#include "testqrcode.h"
#include "testrand.h"
#include "testrestfulpath.h"
#include "testsendmail.h"
#include "testsessionid.h"
#include "testsiteid.h"
#include "testsitepath.h"
#include "testsoft_remove.h"
#include "testsqltuple.h"
#include "teststr2int.h"
#include "teststr_join.h"
#include "teststr_trim.h"
#include "teststrip_html.h"
#include "testto_tree.h"

namespace http
{

    void _initauto_all_httputils()
    {
        // reg_raw(site, path, pre_sync, co_pre, reg_sync, co_reg, mask_code, rate_time, rate_num, title)
        // reg_raw 参数说明 / parameter order:
        //   1. site       : 域名字符串（空串 '' 表示全局 slot，等价于 mainhost）
        //   2. path       : 注册的 URL 路径，:param 段已被剥掉（实际注册的是固定段前缀）
        //   3. pre_sync   : 同步 pre 函数（std::string 返回），无 pre 则 nullptr
        //   4. co_pre     : 协程 pre 函数（asio::awaitable<std::string> 返回），无则 nullptr
        //   5. reg_sync   : 同步 handler（std::string 返回），另一个 handler 槽置 nullptr
        //   6. co_reg     : 协程 handler（asio::awaitable<std::string> 返回），另一个槽置 nullptr
        //   7. mask_code  : 注解 //@urlpath(pre,handler):maskcode(n) 里的 n，无则默认为 0
        //   8. rate_time  : 注解 //@urlpath(...):ratelimit(time,num) 的第一个参数，无则默认为 0
        //   9. rate_num   : 注解 //@urlpath(...):ratelimit(time,num) 的第二个参数，无则默认为 0
        //   10. title     : 注解 //@urlpath(...):title(名称) 里的名称，引号写法可选，无则默认为空串
        //
        // reg_urlpath(site, path, {param_names...})
        //   当 URL 含 :param 段时，紧随 reg_raw 之后注册参数名表；无参数则不生成
        reg_raw("", "/admin/addarticle", admin_islogin, nullptr, admin_addarticle, nullptr, 0, 0, 0, ""); // controller/src/admin/articles.cpp:12
        reg_raw("", "/admin/addarticlepost", admin_islogin, nullptr, admin_addarticlepost, nullptr, 0, 0, 0, ""); // controller/src/admin/articles.cpp:47
        reg_raw("", "/admin/editarticle", admin_islogin, nullptr, admin_editarticle, nullptr, 0, 0, 0, ""); // controller/src/admin/articles.cpp:113
        reg_raw("", "/admin/editarticlepost", admin_islogin, nullptr, admin_editarticlepost, nullptr, 0, 0, 0, ""); // controller/src/admin/articles.cpp:167
        reg_raw("", "/admin/deletearticle", admin_isloginjson, nullptr, admin_deletearticle, nullptr, 0, 0, 0, ""); // controller/src/admin/articles.cpp:230
        reg_raw("", "/admin/gettoparticle", admin_isloginjson, nullptr, admin_gettoparticle, nullptr, 0, 0, 0, ""); // controller/src/admin/articles.cpp:260
        reg_raw("", "/admin/updatearticlesort", admin_isloginjson, nullptr, admin_updatearticlesort, nullptr, 0, 0, 0, ""); // controller/src/admin/articles.cpp:342
        reg_raw("", "/admin/updatearticleview", admin_isloginjson, nullptr, admin_updatearticleview, nullptr, 0, 0, 0, ""); // controller/src/admin/articles.cpp:363
        reg_raw("", "/admin/updatearticleishome", admin_isloginjson, nullptr, admin_updatearticleishome, nullptr, 0, 0, 0, ""); // controller/src/admin/articles.cpp:386
        reg_raw("", "/admin/listarticle", admin_islogin, nullptr, admin_listarticle, nullptr, 0, 0, 0, ""); // controller/src/admin/articles.cpp:409
        reg_raw("", "/attachfile/gateway", admin_islogin, nullptr, attachfile_gateway, nullptr, 0, 0, 0, ""); // controller/src/admin/attachfile.cpp:11
        reg_raw("", "/attachimg/gateway", admin_islogin, nullptr, attachimg_gateway, nullptr, 0, 0, 0, ""); // controller/src/admin/attachfile.cpp:52
        reg_raw("", "/attachfile/delete", admin_islogin, nullptr, attachfile_delete, nullptr, 0, 0, 0, ""); // controller/src/admin/attachfile.cpp:95
        reg_raw("", "/attachimg/delete", admin_islogin, nullptr, attachimg_delete, nullptr, 0, 0, 0, ""); // controller/src/admin/attachfile.cpp:162
        reg_raw("", "/attachfile/upload", admin_islogin, nullptr, attachfile_upload, nullptr, 0, 0, 0, ""); // controller/src/admin/attachfile.cpp:211
        reg_raw("", "/attachfile/uploadpost", admin_islogin, nullptr, attachfile_uploadpost, nullptr, 0, 0, 0, ""); // controller/src/admin/attachfile.cpp:218
        reg_raw("", "/admin/attachselectfiles", admin_islogin, nullptr, admin_attachselectfiles, nullptr, 0, 0, 0, ""); // controller/src/admin/attachfile.cpp:517
        reg_raw("", "/admin/marcatalogue", admin_islogin, nullptr, admin_marcatalogue, nullptr, 0, 0, 0, ""); // controller/src/admin/category.cpp:10
        reg_raw("", "/admin/addcataloguepost", admin_islogin, nullptr, admin_addcataloguepost, nullptr, 0, 0, 0, ""); // controller/src/admin/category.cpp:41
        reg_raw("", "/admin/editcataloguepost", admin_islogin, nullptr, admin_editcataloguepost, nullptr, 0, 0, 0, ""); // controller/src/admin/category.cpp:77
        reg_raw("", "/admin/deletecatalogue", admin_islogin, nullptr, admin_deletecatalogue, nullptr, 0, 0, 0, ""); // controller/src/admin/category.cpp:92
        reg_raw("", "/admin/hostlog", admin_islogin, nullptr, admin_hostlog, nullptr, 0, 0, 0, ""); // controller/src/admin/hostlog.cpp:11
        reg_raw("", "/admin/hostlogclearall", admin_islogin, nullptr, admin_hostlogclearall, nullptr, 0, 0, 0, ""); // controller/src/admin/hostlog.cpp:60
        reg_raw("", "/admin/hostlogclearbefore", admin_islogin, nullptr, admin_hostlogclearbefore, nullptr, 0, 0, 0, ""); // controller/src/admin/hostlog.cpp:79
        reg_raw("", "/admin/hostlogstats", admin_islogin, nullptr, admin_hostlogstats, nullptr, 0, 0, 0, ""); // controller/src/admin/hostlog.cpp:114
        reg_raw("", "/admin/login", admin_csrf_issue, nullptr, admin_login, nullptr, 0, 0, 0, ""); // controller/src/admin/main.cpp:50
        reg_raw("", "/admin/loginpost", admin_csrf_check, nullptr, admin_loginpost, nullptr, 0, 60, 5, ""); // controller/src/admin/main.cpp:58
        reg_raw("", "/admin/logout", nullptr, nullptr, admin_logout, nullptr, 0, 0, 0, ""); // controller/src/admin/main.cpp:176
        reg_raw("", "/admin/islogin", nullptr, nullptr, admin_islogin, nullptr, 0, 0, 0, ""); // controller/src/admin/main.cpp:191
        reg_raw("", "/admin/isloginjson", nullptr, nullptr, admin_isloginjson, nullptr, 0, 0, 0, ""); // controller/src/admin/main.cpp:202
        reg_raw("", "/admin/main", admin_islogin, nullptr, admin_main, nullptr, 0, 0, 0, ""); // controller/src/admin/main.cpp:216
        reg_raw("", "/admin/welcome", admin_islogin, nullptr, admin_welcome, nullptr, 0, 0, 0, ""); // controller/src/admin/main.cpp:229
        reg_raw("", "/admin/siteinfo", admin_islogin, nullptr, admin_siteinfo, nullptr, 0, 0, 0, ""); // controller/src/admin/main.cpp:254
        reg_raw("", "/admin/siteinfopost", admin_islogin, nullptr, admin_siteinfopost, nullptr, 0, 0, 0, ""); // controller/src/admin/main.cpp:279
        reg_raw("", "/admin/footscript", admin_islogin, nullptr, admin_footscript, nullptr, 0, 0, 0, ""); // controller/src/admin/main.cpp:337
        reg_raw("", "/admin/footscriptpost", admin_islogin, nullptr, admin_footscriptpost, nullptr, 0, 0, 0, ""); // controller/src/admin/main.cpp:358
        reg_raw("", "/admin/copyright", admin_islogin, nullptr, admin_copyright, nullptr, 0, 0, 0, ""); // controller/src/admin/main.cpp:401
        reg_raw("", "/admin/copyrightpost", admin_islogin, nullptr, admin_copyrightpost, nullptr, 0, 0, 0, ""); // controller/src/admin/main.cpp:422
        reg_raw("", "/admin/sitelogo", admin_islogin, nullptr, admin_sitelogo, nullptr, 0, 0, 0, ""); // controller/src/admin/main.cpp:465
        reg_raw("", "/admin/sitelogopost", admin_islogin, nullptr, admin_sitelogopost, nullptr, 0, 0, 0, ""); // controller/src/admin/main.cpp:487
        reg_raw("", "/admin/sitebannerpost", admin_islogin, nullptr, admin_sitebannerpost, nullptr, 0, 0, 0, ""); // controller/src/admin/main.cpp:673
        reg_raw("", "/admin/userinfo", admin_islogin, nullptr, admin_userinfo, nullptr, 0, 0, 0, ""); // controller/src/admin/main.cpp:859
        reg_raw("", "/admin/editpassword", admin_islogin, nullptr, admin_editpassword, nullptr, 0, 0, 0, ""); // controller/src/admin/main.cpp:899
        reg_raw("", "/admin/editpwdpost", admin_islogin, nullptr, admin_editpwdpost, nullptr, 0, 0, 0, ""); // controller/src/admin/main.cpp:908
        reg_raw("", "/admin/favicon", admin_islogin, nullptr, admin_favicon, nullptr, 0, 0, 0, ""); // controller/src/admin/main.cpp:980
        reg_raw("", "/admin/faviconpost", admin_islogin, nullptr, admin_faviconpost, nullptr, 0, 0, 0, ""); // controller/src/admin/main.cpp:988
        reg_raw("", "/admin/marbrand", admin_islogin, nullptr, admin_marbrand, nullptr, 0, 0, 0, ""); // controller/src/admin/marbrand.cpp:10
        reg_raw("", "/admin/brandaddpost", admin_islogin, nullptr, admin_brandaddpost, nullptr, 0, 0, 0, ""); // controller/src/admin/marbrand.cpp:85
        reg_raw("", "/admin/deletebrand", admin_islogin, nullptr, admin_deletebrand, nullptr, 0, 0, 0, ""); // controller/src/admin/marbrand.cpp:119
        reg_raw("", "/admin/updatebrandsort", admin_isloginjson, nullptr, admin_updatebrandsort, nullptr, 0, 0, 0, ""); // controller/src/admin/marbrand.cpp:134
        reg_raw("", "/admin/marhome", admin_islogin, nullptr, admin_marhome, nullptr, 0, 0, 0, ""); // controller/src/admin/marhome.cpp:10
        reg_raw("", "/admin/edithomeblockpic", admin_islogin, nullptr, admin_edithomeblockpic, nullptr, 0, 0, 0, ""); // controller/src/admin/marhome.cpp:38
        reg_raw("", "/admin/updatehomeblocksort", admin_islogin, nullptr, admin_updatehomeblocksort, nullptr, 0, 0, 0, ""); // controller/src/admin/marhome.cpp:66
        reg_raw("", "/admin/addhomepic", admin_islogin, nullptr, admin_addhomepic, nullptr, 0, 0, 0, ""); // controller/src/admin/marhome.cpp:89
        reg_raw("", "/admin/addhometext", admin_islogin, nullptr, admin_addhometext, nullptr, 0, 0, 0, ""); // controller/src/admin/marhome.cpp:96
        reg_raw("", "/admin/addhometopic", admin_islogin, nullptr, admin_addhometopic, nullptr, 0, 0, 0, ""); // controller/src/admin/marhome.cpp:102
        reg_raw("", "/admin/addhomecontent", admin_islogin, nullptr, admin_addhomecontent, nullptr, 0, 0, 0, ""); // controller/src/admin/marhome.cpp:125
        reg_raw("", "/admin/edithomeblockcontent", admin_islogin, nullptr, admin_edithomeblockcontent, nullptr, 0, 0, 0, ""); // controller/src/admin/marhome.cpp:148
        reg_raw("", "/admin/edithomeblocktopic", admin_islogin, nullptr, admin_edithomeblocktopic, nullptr, 0, 0, 0, ""); // controller/src/admin/marhome.cpp:198
        reg_raw("", "/admin/edithomeblockpost", admin_islogin, nullptr, admin_edithomeblockpost, nullptr, 0, 0, 0, ""); // controller/src/admin/marhome.cpp:247
        reg_raw("", "/admin/addhomeblockpost", admin_islogin, nullptr, admin_addhomeblockpost, nullptr, 0, 0, 0, ""); // controller/src/admin/marhome.cpp:296
        reg_raw("", "/admin/addhomehot", admin_islogin, nullptr, admin_addhomehot, nullptr, 0, 0, 0, ""); // controller/src/admin/marhome.cpp:348
        reg_raw("", "/admin/edithomeblockhot", admin_islogin, nullptr, admin_edithomeblockhot, nullptr, 0, 0, 0, ""); // controller/src/admin/marhome.cpp:371
        reg_raw("", "/admin/edithomeblocktext", admin_islogin, nullptr, admin_edithomeblocktext, nullptr, 0, 0, 0, ""); // controller/src/admin/marhome.cpp:421
        reg_raw("", "/admin/deletehomeblock", admin_islogin, nullptr, admin_deletehomeblock, nullptr, 0, 0, 0, ""); // controller/src/admin/marhome.cpp:441
        reg_raw("", "/admin/homedesign", admin_islogin, nullptr, admin_homedesign, nullptr, 0, 0, 0, ""); // controller/src/admin/marhome.cpp:465
        reg_raw("", "/admin/edithomeblockmulit", admin_islogin, nullptr, admin_edithomeblockmulit, nullptr, 0, 0, 0, ""); // controller/src/admin/marhome.cpp:471
        reg_raw("", "/admin/addproduct", admin_islogin, nullptr, admin_addproduct, nullptr, 64, 0, 0, "新增产品表单"); // controller/src/admin/marproduct.cpp:14
        reg_raw("", "/admin/addproductpost", admin_islogin, nullptr, admin_addproductpost, nullptr, 128, 0, 0, "新增产品保存"); // controller/src/admin/marproduct.cpp:79
        reg_raw("", "/admin/editproductpost", admin_islogin, nullptr, admin_editproductpost, nullptr, 256, 0, 0, "修改产品保存"); // controller/src/admin/marproduct.cpp:180
        reg_raw("", "/admin/getcategorytopproduct", admin_islogin, nullptr, admin_getcategorytopproduct, nullptr, 0, 0, 0, "取同级分类"); // controller/src/admin/marproduct.cpp:280
        reg_raw("", "/admin/editproduct", admin_islogin, nullptr, admin_editproduct, nullptr, 512, 0, 0, "修改产品表单"); // controller/src/admin/marproduct.cpp:342
        reg_raw("", "/admin/listproduct", admin_islogin, nullptr, admin_listproduct, nullptr, 0, 0, 0, "产品列表"); // controller/src/admin/marproduct.cpp:440
        reg_raw("", "/admin/marproductattach", admin_islogin, nullptr, admin_marproductattach, nullptr, 0, 0, 0, "产品附件查看"); // controller/src/admin/marproduct.cpp:520
        reg_raw("", "/admin/deleteproduct", admin_islogin, nullptr, admin_deleteproduct, nullptr, 0, 0, 0, "删除产品跳转"); // controller/src/admin/marproduct.cpp:601
        reg_raw("", "/admin/deleteproductajax", admin_islogin, nullptr, admin_deleteproductajax, nullptr, 0, 0, 0, "删除产品AJAX"); // controller/src/admin/marproduct.cpp:619
        reg_raw("", "/admin/updateproducthome", admin_islogin, nullptr, admin_updateproducthome, nullptr, 0, 0, 0, "产品首页开关"); // controller/src/admin/marproduct.cpp:638
        reg_raw("", "/admin/updateproductstore", admin_islogin, nullptr, admin_updateproductstore, nullptr, 0, 0, 0, "产品精品开关"); // controller/src/admin/marproduct.cpp:659
        reg_raw("", "/admin/updateproductview", admin_islogin, nullptr, admin_updateproductview, nullptr, 0, 0, 0, "产品展示开关"); // controller/src/admin/marproduct.cpp:679
        reg_raw("", "/admin/updateproductsort", admin_islogin, nullptr, admin_updateproductsort, nullptr, 0, 0, 0, "产品排序值"); // controller/src/admin/marproduct.cpp:699
        reg_raw("", "/admin/menu", nullptr, nullptr, admin_menu, nullptr, 0, 0, 0, ""); // controller/src/admin/menu.cpp:12
        reg_raw("", "/admin/vuetest", nullptr, nullptr, admin_vuetest, nullptr, 0, 0, 0, ""); // controller/src/admin/menu.cpp:21
        reg_raw("", "/admin/dashboard", nullptr, nullptr, admin_dashboard, nullptr, 0, 0, 0, ""); // controller/src/admin/menu.cpp:30
        reg_raw("", "/admin/jstimetest", nullptr, nullptr, admin_jstimetest, nullptr, 0, 0, 0, ""); // controller/src/admin/menu.cpp:39
        reg_raw("", "/admin/testelementplus", nullptr, nullptr, admin_testelementplus, nullptr, 0, 0, 0, ""); // controller/src/admin/menu.cpp:48
        reg_raw("", "/admin/testgetjson", nullptr, nullptr, admin_testgetjson, nullptr, 0, 0, 0, ""); // controller/src/admin/menu.cpp:58
        reg_raw("", "/admin/sitemap", admin_islogin, nullptr, admin_sitemap, nullptr, 0, 0, 0, ""); // controller/src/admin/sitemap.cpp:199
        reg_raw("", "/admin/sitemapcreate", admin_islogin, nullptr, admin_sitemapcreate, nullptr, 0, 0, 0, ""); // controller/src/admin/sitemap.cpp:255
        reg_raw("", "/admin/subjects", admin_islogin, nullptr, admin_subjects, nullptr, 0, 0, 0, ""); // controller/src/admin/subjects.cpp:204
        reg_raw("", "/admin/subjectedit", admin_islogin, nullptr, admin_subjectedit, nullptr, 0, 0, 0, ""); // controller/src/admin/subjects.cpp:245
        reg_raw("", "/admin/subjectpost", admin_islogin, nullptr, admin_subjectpost, nullptr, 0, 0, 0, ""); // controller/src/admin/subjects.cpp:325
        reg_raw("", "/admin/subjectraw", admin_islogin, nullptr, admin_subjectraw, nullptr, 0, 0, 0, ""); // controller/src/admin/subjects.cpp:417
        reg_raw("", "/admin/subjectrawpost", admin_islogin, nullptr, admin_subjectrawpost, nullptr, 0, 0, 0, ""); // controller/src/admin/subjects.cpp:426
        reg_raw("", "/admin/llmstxt", admin_islogin, nullptr, admin_llmstxt, nullptr, 0, 0, 0, ""); // controller/src/admin/subjects.cpp:490
        reg_raw("", "/admin/llmstxtpost", admin_islogin, nullptr, admin_llmstxtpost, nullptr, 0, 0, 0, ""); // controller/src/admin/subjects.cpp:518
        reg_raw("", "/admin/subjectdelete", admin_islogin, nullptr, admin_subjectdelete, nullptr, 0, 0, 0, ""); // controller/src/admin/subjects.cpp:547
        reg_raw("", "/admin/addtopic", admin_islogin, nullptr, admin_addtopic, nullptr, 0, 0, 0, ""); // controller/src/admin/topics.cpp:12
        reg_raw("", "/admin/edittopic", admin_islogin, nullptr, admin_edittopic, nullptr, 0, 0, 0, ""); // controller/src/admin/topics.cpp:46
        reg_raw("", "/admin/martopic", admin_islogin, nullptr, admin_martopic, nullptr, 0, 0, 0, ""); // controller/src/admin/topics.cpp:98
        reg_raw("", "/admin/updatetopicsort", admin_isloginjson, nullptr, admin_updatetopicsort, nullptr, 0, 0, 0, ""); // controller/src/admin/topics.cpp:152
        reg_raw("", "/admin/addtopicpost", admin_isloginjson, nullptr, admin_addtopicpost, nullptr, 0, 0, 0, ""); // controller/src/admin/topics.cpp:173
        reg_raw("", "/admin/deletetopic", admin_isloginjson, nullptr, admin_deletetopic, nullptr, 0, 0, 0, ""); // controller/src/admin/topics.cpp:255
        reg_raw("", "/admin/edittopicpost", admin_isloginjson, nullptr, admin_edittopicpost, nullptr, 0, 0, 0, ""); // controller/src/admin/topics.cpp:309
        reg_raw("", "/admin/topicfileupload", admin_isloginjson, nullptr, admin_topicfileupload, nullptr, 0, 0, 0, ""); // controller/src/admin/topics.cpp:401
        reg_raw("", "/admin/topicimgtextupload", admin_isloginjson, nullptr, admin_topicimgtextupload, nullptr, 0, 0, 0, ""); // controller/src/admin/topics.cpp:433
        reg_raw("", "/admin/updatetopicview", admin_isloginjson, nullptr, admin_updatetopicview, nullptr, 0, 0, 0, ""); // controller/src/admin/topics.cpp:476
        reg_raw("", "/admin/updatetopicsideblocksort", admin_isloginjson, nullptr, admin_updatetopicsideblocksort, nullptr, 0, 0, 0, ""); // controller/src/admin/topics.cpp:499
        reg_raw("", "/admin/edittopicside", admin_isloginjson, nullptr, admin_edittopicside, nullptr, 0, 0, 0, ""); // controller/src/admin/topics.cpp:522
        reg_raw("", "/admin/addtopicsidepick", admin_isloginjson, nullptr, admin_addtopicsidepick, nullptr, 0, 0, 0, ""); // controller/src/admin/topics.cpp:552
        reg_raw("", "/admin/addtopicsidetext", admin_isloginjson, nullptr, admin_addtopicsidetext, nullptr, 0, 0, 0, ""); // controller/src/admin/topics.cpp:609
        reg_raw("", "/admin/addtopicsideblockpost", admin_isloginjson, nullptr, admin_addtopicsideblockpost, nullptr, 0, 0, 0, ""); // controller/src/admin/topics.cpp:621
        reg_raw("", "/admin/deletetopicsideblock", admin_isloginjson, nullptr, admin_deletetopicsideblock, nullptr, 0, 0, 0, ""); // controller/src/admin/topics.cpp:670
        reg_raw("", "/admin/edittopicsideblocktext", admin_isloginjson, nullptr, admin_edittopicsideblocktext, nullptr, 0, 0, 0, ""); // controller/src/admin/topics.cpp:700
        reg_raw("", "/admin/edittopicsideblockpick", admin_isloginjson, nullptr, admin_edittopicsideblockpick, nullptr, 0, 0, 0, ""); // controller/src/admin/topics.cpp:728
        reg_raw("", "/admin/edittopicsideblockpost", admin_isloginjson, nullptr, admin_edittopicsideblockpost, nullptr, 0, 0, 0, ""); // controller/src/admin/topics.cpp:796
        reg_raw("", "/api/departments/addpost", nullptr, nullptr, pxapidepartmentsaddpost, nullptr, 0, 0, 0, ""); // controller/src/apicrudtest.cpp:12
        reg_raw("", "/api/departments/editpost", nullptr, nullptr, pxapidepartmentseditpost, nullptr, 0, 0, 0, ""); // controller/src/apicrudtest.cpp:60
        reg_raw("", "/api/departments/list", nullptr, nullptr, pxapidepartmentslist, nullptr, 0, 0, 0, ""); // controller/src/apicrudtest.cpp:118
        reg_raw("", "/api/departments/deletedep", nullptr, nullptr, pxapipagesdepartlist, nullptr, 0, 0, 0, ""); // controller/src/apicrudtest.cpp:161
        reg_raw("", "/api/dev/hostcors", nullptr, nullptr, api_dev_hostcors, nullptr, 0, 0, 0, ""); // controller/src/devcors.cpp:11
        reg_raw("", "/github/bind", admin_islogin, nullptr, github_bind, nullptr, 0, 0, 0, ""); // controller/src/github/github_bind.cpp:26
        reg_raw("", "/github/callback", admin_islogin, nullptr, github_callback, nullptr, 0, 0, 0, ""); // controller/src/github/github_callback.cpp:25
        reg_raw("", "/github/list", admin_islogin, nullptr, github_list, nullptr, 0, 0, 0, ""); // controller/src/github/github_page.cpp:21
        reg_raw("", "/github/quickbind", admin_islogin, nullptr, github_quickbind, nullptr, 0, 0, 0, ""); // controller/src/github/github_quickbind.cpp:21
        reg_raw("", "/github/sync", nullptr, nullptr, github_sync, nullptr, 0, 0, 0, ""); // controller/src/github/github_sync.cpp:34
        reg_raw("", "/github/sync/arm", nullptr, nullptr, github_sync_arm, nullptr, 0, 0, 0, ""); // controller/src/github/github_sync.cpp:211
        reg_raw("", "/github/unbind", admin_isloginjson, nullptr, github_unbind, nullptr, 0, 0, 0, ""); // controller/src/github/github_unbind.cpp:22
        reg_raw("", "/imageapi/gateway", nullptr, nullptr, imageapi_gateway, nullptr, 0, 0, 0, ""); // controller/src/imageapi.cpp:10
        reg_raw("", "/imageapi/upload", nullptr, nullptr, imageapi_upload, nullptr, 0, 0, 0, ""); // controller/src/imageapi.cpp:104
        reg_raw("", "/oauth/authorize", nullptr, nullptr, oauth_authorize, nullptr, 0, 0, 0, ""); // controller/src/oauth/oauth_authorize.cpp:183
        reg_raw("", "/oauth/authorize/approve", nullptr, nullptr, oauth_authorize_approve, nullptr, 0, 0, 0, ""); // controller/src/oauth/oauth_authorize.cpp:236
        reg_raw("", "/oauth/bearerauth", nullptr, nullptr, oauth_bearerauth, nullptr, 0, 0, 0, ""); // controller/src/oauth/oauth_bearerauth.cpp:36
        reg_raw("", "/oauth/client/add", admin_isloginjson, nullptr, oauth_client_add, nullptr, 0, 0, 0, ""); // controller/src/oauth/oauth_client_add.cpp:26
        reg_raw("", "/oauth/introspect", nullptr, nullptr, oauth_introspect, nullptr, 0, 0, 0, ""); // controller/src/oauth/oauth_introspect.cpp:46
        reg_raw("", "/oauth/jwks", nullptr, nullptr, oauth_jwks, nullptr, 0, 0, 0, ""); // controller/src/oauth/oauth_jwks.cpp:17
        reg_raw("", "/oauth/metadata", nullptr, nullptr, oauth_metadata, nullptr, 0, 0, 0, ""); // controller/src/oauth/oauth_metadata.cpp:21
        reg_raw("", "/oauth/purge", nullptr, nullptr, oauth_purge, nullptr, 0, 0, 0, ""); // controller/src/oauth/oauth_purge.cpp:29
        reg_raw("", "/oauth/purge/arm", nullptr, nullptr, oauth_purge_arm, nullptr, 0, 0, 0, ""); // controller/src/oauth/oauth_purge.cpp:68
        reg_raw("", "/oauth/revoke", nullptr, nullptr, oauth_revoke, nullptr, 0, 0, 0, ""); // controller/src/oauth/oauth_revoke.cpp:31
        reg_raw("", "/oauth/token", nullptr, nullptr, oauth_token, nullptr, 0, 0, 0, ""); // controller/src/oauth/oauth_token.cpp:103
        reg_raw("", "/oauth/userinfo", oauth_bearerauth, nullptr, oauth_userinfo, nullptr, 0, 0, 0, ""); // controller/src/oauth/oauth_userinfo.cpp:15
        reg_raw("", "/oauth_client/page", nullptr, nullptr, oauth_client_page, nullptr, 0, 0, 0, ""); // controller/src/oauth_client/oauth_client_demo.cpp:104
        reg_raw("", "/oauth_client/client_credentials", nullptr, nullptr, oauth_client_cc, nullptr, 0, 0, 0, ""); // controller/src/oauth_client/oauth_client_demo.cpp:124
        reg_raw("", "/oauth_client/build_authorize", nullptr, nullptr, oauth_client_build_auth, nullptr, 0, 0, 0, ""); // controller/src/oauth_client/oauth_client_demo.cpp:152
        reg_raw("", "/oauth_client/exchange_code", nullptr, nullptr, oauth_client_exchange, nullptr, 0, 0, 0, ""); // controller/src/oauth_client/oauth_client_demo.cpp:195
        reg_raw("", "/oauth_client/refresh", nullptr, nullptr, oauth_client_refresh, nullptr, 0, 0, 0, ""); // controller/src/oauth_client/oauth_client_demo.cpp:220
        reg_raw("", "/oauth_client/introspect", nullptr, nullptr, oauth_client_introspect, nullptr, 0, 0, 0, ""); // controller/src/oauth_client/oauth_client_demo.cpp:243
        reg_raw("", "/oauth_client/revoke", nullptr, nullptr, oauth_client_revoke, nullptr, 0, 0, 0, ""); // controller/src/oauth_client/oauth_client_demo.cpp:267
        reg_raw("", "/admin/rbac/check", admin_isloginjson, nullptr, rbac_check, nullptr, 0, 0, 0, ""); // controller/src/rbac/check.cpp:11
        reg_raw("", "/admin/rbac/perm/list", admin_isloginjson, nullptr, rbac_perm_list, nullptr, 0, 0, 0, ""); // controller/src/rbac/perm.cpp:14
        reg_raw("", "/admin/rbac/role", admin_islogin, nullptr, rbac_page_role, nullptr, 0, 0, 0, ""); // controller/src/rbac/rbacpage.cpp:16
        reg_raw("", "/admin/rbac/roleperm", admin_islogin, nullptr, rbac_page_roleperm, nullptr, 0, 0, 0, ""); // controller/src/rbac/rbacpage.cpp:87
        reg_raw("", "/admin/rbac/userrole", admin_islogin, nullptr, rbac_page_userrole, nullptr, 0, 0, 0, ""); // controller/src/rbac/rbacpage.cpp:188
        reg_raw("", "/admin/rbac/role/list", admin_isloginjson, nullptr, rbac_role_list, nullptr, 0, 0, 0, ""); // controller/src/rbac/role.cpp:41
        reg_raw("", "/admin/rbac/role/add", admin_isloginjson, nullptr, rbac_role_add, nullptr, 0, 0, 0, ""); // controller/src/rbac/role.cpp:74
        reg_raw("", "/admin/rbac/role/edit", admin_isloginjson, nullptr, rbac_role_edit, nullptr, 0, 0, 0, ""); // controller/src/rbac/role.cpp:127
        reg_raw("", "/admin/rbac/role/delete", admin_isloginjson, nullptr, rbac_role_delete, nullptr, 0, 0, 0, ""); // controller/src/rbac/role.cpp:198
        reg_raw("", "/admin/rbac/roleperm/list", admin_isloginjson, nullptr, rbac_roleperm_list, nullptr, 0, 0, 0, ""); // controller/src/rbac/role.cpp:298
        reg_raw("", "/admin/rbac/roleperm/bind", admin_isloginjson, nullptr, rbac_roleperm_bind, nullptr, 0, 0, 0, ""); // controller/src/rbac/role.cpp:334
        reg_raw("", "/admin/rbac/roleperm/unbind", admin_isloginjson, nullptr, rbac_roleperm_unbind, nullptr, 0, 0, 0, ""); // controller/src/rbac/role.cpp:420
        reg_raw("", "/admin/rbac/sysuser", admin_islogin, nullptr, rbac_sysuser_page, nullptr, 0, 0, 0, ""); // controller/src/rbac/sysuser.cpp:27
        reg_raw("", "/admin/rbac/sysuser/add", admin_isloginjson, nullptr, rbac_sysuser_add, nullptr, 0, 0, 0, ""); // controller/src/rbac/sysuser.cpp:85
        reg_raw("", "/admin/rbac/sysuser/delete", admin_isloginjson, nullptr, rbac_sysuser_delete, nullptr, 0, 0, 0, ""); // controller/src/rbac/sysuser.cpp:150
        reg_raw("", "/admin/rbac/userrole/list", admin_isloginjson, nullptr, rbac_userrole_list, nullptr, 0, 0, 0, ""); // controller/src/rbac/userrole.cpp:55
        reg_raw("", "/admin/rbac/userrole/save", admin_isloginjson, nullptr, rbac_userrole_save, nullptr, 0, 0, 0, ""); // controller/src/rbac/userrole.cpp:90
        reg_raw("", "/metrics", nullptr, nullptr, paozhu_metrics, nullptr, 0, 0, 0, ""); // controller/src/serverwatch.cpp:400
        reg_raw("", "/paozhu_status", nullptr, nullptr, paozhu_metrics_legacy, nullptr, 0, 0, 0, ""); // controller/src/serverwatch.cpp:413
        reg_raw("", "/superadmin/rbac/companyperm", superadmin_islogin, nullptr, superadmin_rbac_companyperm, nullptr, 0, 0, 0, ""); // controller/src/superadmin/rbac/companyperm.cpp:26
        reg_raw("", "/superadmin/rbac/companyperm/save", superadmin_isloginjson, nullptr, superadmin_rbac_companyperm_save, nullptr, 0, 0, 0, ""); // controller/src/superadmin/rbac/companyperm.cpp:148
        reg_raw("", "/superadmin/rbac/perm", superadmin_islogin, nullptr, superadmin_rbac_perm_list, nullptr, 0, 0, 0, ""); // controller/src/superadmin/rbac/rbacperm.cpp:14
        reg_raw("", "/superadmin/rbac/perm/editpost", superadmin_isloginjson, nullptr, superadmin_rbac_perm_editpost, nullptr, 0, 0, 0, ""); // controller/src/superadmin/rbac/rbacperm.cpp:70
        reg_raw("", "/superadmin/rbac/perm/toggle", superadmin_isloginjson, nullptr, superadmin_rbac_perm_toggle, nullptr, 0, 0, 0, ""); // controller/src/superadmin/rbac/rbacperm.cpp:127
        reg_raw("", "/superadmin/rbac/role", superadmin_islogin, nullptr, superadmin_rbac_role_list, nullptr, 0, 0, 0, ""); // controller/src/superadmin/rbac/rbacrole.cpp:41
        reg_raw("", "/superadmin/rbac/role/addpost", superadmin_isloginjson, nullptr, superadmin_rbac_role_addpost, nullptr, 0, 0, 0, ""); // controller/src/superadmin/rbac/rbacrole.cpp:71
        reg_raw("", "/superadmin/rbac/role/editpost", superadmin_isloginjson, nullptr, superadmin_rbac_role_editpost, nullptr, 0, 0, 0, ""); // controller/src/superadmin/rbac/rbacrole.cpp:119
        reg_raw("", "/superadmin/rbac/role/delete", superadmin_isloginjson, nullptr, superadmin_rbac_role_delete, nullptr, 0, 0, 0, ""); // controller/src/superadmin/rbac/rbacrole.cpp:168
        reg_raw("", "/superadmin/rbac/roleperm", superadmin_islogin, nullptr, superadmin_rbac_roleperm, nullptr, 0, 0, 0, ""); // controller/src/superadmin/rbac/rbacrole.cpp:278
        reg_raw("", "/superadmin/rbac/roleperm/save", superadmin_isloginjson, nullptr, superadmin_rbac_roleperm_save, nullptr, 0, 0, 0, ""); // controller/src/superadmin/rbac/rbacrole.cpp:355
        reg_raw("", "/superadmin/rbac/user", superadmin_islogin, nullptr, superadmin_rbac_user_list, nullptr, 0, 0, 0, ""); // controller/src/superadmin/rbac/rbacuser.cpp:69
        reg_raw("", "/superadmin/rbac/user/add", superadmin_islogin, nullptr, superadmin_rbac_user_add, nullptr, 0, 0, 0, ""); // controller/src/superadmin/rbac/rbacuser.cpp:136
        reg_raw("", "/superadmin/rbac/user/addpost", superadmin_isloginjson, nullptr, superadmin_rbac_user_addpost, nullptr, 0, 0, 0, ""); // controller/src/superadmin/rbac/rbacuser.cpp:149
        reg_raw("", "/superadmin/rbac/user/edit", superadmin_islogin, nullptr, superadmin_rbac_user_edit, nullptr, 0, 0, 0, ""); // controller/src/superadmin/rbac/rbacuser.cpp:209
        reg_raw("", "/superadmin/rbac/user/editpost", superadmin_isloginjson, nullptr, superadmin_rbac_user_editpost, nullptr, 0, 0, 0, ""); // controller/src/superadmin/rbac/rbacuser.cpp:256
        reg_raw("", "/superadmin/rbac/user/toggle", superadmin_isloginjson, nullptr, superadmin_rbac_user_toggle, nullptr, 0, 0, 0, ""); // controller/src/superadmin/rbac/rbacuser.cpp:360
        reg_raw("", "/superadmin/rbac/userrole", superadmin_islogin, nullptr, superadmin_rbac_userrole, nullptr, 0, 0, 0, ""); // controller/src/superadmin/rbac/rbacuserrole.cpp:17
        reg_raw("", "/superadmin/rbac/userrole/save", superadmin_isloginjson, nullptr, superadmin_rbac_userrole_save, nullptr, 0, 0, 0, ""); // controller/src/superadmin/rbac/rbacuserrole.cpp:75
        reg_raw("", "/superadmin/registerfunc", superadmin_islogin, nullptr, superadmin_registerfunc, nullptr, 0, 0, 0, ""); // controller/src/superadmin/rbac/registerfunc.cpp:17
        reg_raw("", "/superadmin/registerfunc/save", superadmin_isloginjson, nullptr, superadmin_registerfunc_save, nullptr, 0, 0, 0, ""); // controller/src/superadmin/rbac/registerfunc.cpp:206
        reg_raw("", "/superadmin/login", nullptr, nullptr, superadmin_login, nullptr, 0, 0, 0, ""); // controller/src/superadmin/supermain.cpp:13
        reg_raw("", "/superadmin/loginpost", nullptr, nullptr, superadmin_loginpost, nullptr, 0, 0, 0, ""); // controller/src/superadmin/supermain.cpp:21
        reg_raw("", "/superadmin/logout", nullptr, nullptr, superadmin_logout, nullptr, 0, 0, 0, ""); // controller/src/superadmin/supermain.cpp:76
        reg_raw("", "/superadmin/islogin", nullptr, nullptr, superadmin_islogin, nullptr, 0, 0, 0, ""); // controller/src/superadmin/supermain.cpp:87
        reg_raw("", "/superadmin/isloginjson", nullptr, nullptr, superadmin_isloginjson, nullptr, 0, 0, 0, ""); // controller/src/superadmin/supermain.cpp:98
        reg_raw("", "/superadmin/main", superadmin_islogin, nullptr, superadmin_main, nullptr, 0, 0, 0, ""); // controller/src/superadmin/supermain.cpp:112
        reg_raw("", "/superadmin/editsiteinfo", superadmin_islogin, nullptr, superadmin_editsiteinfo, nullptr, 0, 0, 0, ""); // controller/src/superadmin/supermain.cpp:125
        reg_raw("", "/superadmin/editsiteinfopost", superadmin_islogin, nullptr, superadmin_editsiteinfopost, nullptr, 0, 0, 0, ""); // controller/src/superadmin/supermain.cpp:149
        reg_raw("", "/superadmin/deletesiteinfo", superadmin_islogin, nullptr, superadmin_deletesiteinfo, nullptr, 0, 0, 0, ""); // controller/src/superadmin/supermain.cpp:239
        reg_raw("", "/superadmin/deletesiteinfopost", superadmin_islogin, nullptr, superadmin_deletesiteinfopost, nullptr, 0, 0, 0, ""); // controller/src/superadmin/supermain.cpp:261
        reg_raw("", "/superadmin/addsiteinfo", superadmin_islogin, nullptr, superadmin_addsiteinfo, nullptr, 0, 0, 0, ""); // controller/src/superadmin/supermain.cpp:323
        reg_raw("", "/superadmin/addsiteinfopost", superadmin_islogin, nullptr, superadmin_addsiteinfopost, nullptr, 0, 0, 0, ""); // controller/src/superadmin/supermain.cpp:330
        reg_raw("", "/superadmin/welcome", superadmin_islogin, nullptr, superadmin_welcome, nullptr, 0, 0, 0, ""); // controller/src/superadmin/supermain.cpp:418
        reg_raw("", "/superadmin/listuser", superadmin_islogin, nullptr, superadmin_listuser, nullptr, 0, 0, 0, ""); // controller/src/superadmin/supermain.cpp:451
        reg_raw("", "/superadmin/edituser", superadmin_islogin, nullptr, superadmin_edituser, nullptr, 0, 0, 0, ""); // controller/src/superadmin/supermain.cpp:485
        reg_raw("", "/superadmin/adduser", superadmin_islogin, nullptr, superadmin_adduser, nullptr, 0, 0, 0, ""); // controller/src/superadmin/supermain.cpp:525
        reg_raw("", "/superadmin/adduserpost", superadmin_islogin, nullptr, superadmin_adduserpost, nullptr, 0, 0, 0, ""); // controller/src/superadmin/supermain.cpp:546
        reg_raw("", "/superadmin/edituserpost", superadmin_islogin, nullptr, superadmin_edituserpost, nullptr, 0, 0, 0, ""); // controller/src/superadmin/supermain.cpp:610
        reg_raw("", "/superadmin/deleteuser", superadmin_islogin, nullptr, superadmin_deleteuser, nullptr, 0, 0, 0, ""); // controller/src/superadmin/supermain.cpp:708
        reg_raw("", "/superadmin/userinfo", superadmin_islogin, nullptr, superadmin_userinfo, nullptr, 0, 0, 0, ""); // controller/src/superadmin/supermain.cpp:737
        reg_raw("", "/superadmin/editpassword", superadmin_islogin, nullptr, superadmin_editpassword, nullptr, 0, 0, 0, ""); // controller/src/superadmin/supermain.cpp:776
        reg_raw("", "/superadmin/editpwdpost", superadmin_isloginjson, nullptr, superadmin_editpwdpost, nullptr, 0, 0, 0, ""); // controller/src/superadmin/supermain.cpp:785
        reg_raw("", "/test_acme", nullptr, nullptr, test_acme, nullptr, 0, 0, 0, ""); // controller/src/test_acme.cpp:18
        reg_raw("", "/testalipaydiag", nullptr, nullptr, test_alipay_diag, nullptr, 0, 0, 0, ""); // controller/src/test_alipay.cpp:646
        reg_raw("", "/testalipayqrcode", nullptr, nullptr, test_alipay_qrcode, nullptr, 0, 0, 0, ""); // controller/src/test_alipay.cpp:834
        reg_raw("", "/testalipayquery", nullptr, nullptr, test_alipay_query, nullptr, 0, 0, 0, ""); // controller/src/test_alipay.cpp:1066
        reg_raw("", "/testalipaycancel", nullptr, nullptr, test_alipay_cancel, nullptr, 0, 0, 0, ""); // controller/src/test_alipay.cpp:1131
        reg_raw("", "/testalipayrefund", nullptr, nullptr, test_alipay_refund, nullptr, 0, 0, 0, ""); // controller/src/test_alipay.cpp:1187
        reg_raw("", "/test_chunked", nullptr, nullptr, test_chunked, nullptr, 0, 0, 0, ""); // controller/src/test_chunked.cpp:16
        reg_raw("", "/test_chunkedfile", nullptr, nullptr, test_chunkedfile, nullptr, 0, 0, 0, ""); // controller/src/test_chunked.cpp:47
        reg_raw("", "/test_cols", nullptr, nullptr, test_cols, nullptr, 0, 0, 0, ""); // controller/src/test_cols.cpp:18
        reg_raw("", "/deepseek_api", nullptr, nullptr, test_deepseek_api, nullptr, 0, 0, 0, ""); // controller/src/test_deepseekapi.cpp:12
        reg_raw("", "/test_dir_name", nullptr, nullptr, test_dir_name, nullptr, 0, 0, 0, ""); // controller/src/test_dir_name.cpp:9
        reg_raw("", "/test_escapestr", nullptr, nullptr, test_escapestr, nullptr, 0, 0, 0, ""); // controller/src/test_escape_str.cpp:15
        reg_raw("", "/test_httppeersend", nullptr, nullptr, test_httppeersend, nullptr, 0, 0, 0, ""); // controller/src/test_httppeersend.cpp:14
        reg_raw("", "/test_httppeersend_text", nullptr, nullptr, test_httppeersend_text, nullptr, 0, 0, 0, ""); // controller/src/test_httppeersend.cpp:82
        reg_raw("", "/maskpre/check", nullptr, nullptr, test_mask_pre, nullptr, 0, 0, 0, ""); // controller/src/test_maskcode.cpp:8
        reg_raw("", "/maskpre", test_mask_pre, nullptr, test_maskcode, nullptr, 0, 20, 5, ""); // controller/src/test_maskcode.cpp:22
        reg_raw("", "/maskprehas", test_mask_pre, nullptr, test_maskcodehas, nullptr, 1234, 20, 5, ""); // controller/src/test_maskcode.cpp:29
        reg_raw("", "/test_ormfk_one", nullptr, nullptr, test_ormfk_one, nullptr, 0, 0, 0, ""); // controller/src/test_ormfk.cpp:12
        reg_raw("", "/test_ormfk_many", nullptr, nullptr, test_ormfk_many, nullptr, 0, 0, 0, ""); // controller/src/test_ormfk.cpp:42
        reg_raw("", "/test_ormfk_join", nullptr, nullptr, test_ormfk_join, nullptr, 0, 0, 0, ""); // controller/src/test_ormfk.cpp:85
        reg_raw("", "/test_ormprepared_dsl", nullptr, nullptr, test_ormprepared_dsl, nullptr, 0, 0, 0, ""); // controller/src/test_ormprepared.cpp:22
        reg_raw("", "/test_ormprepared_exec", nullptr, nullptr, test_ormprepared_exec, nullptr, 0, 0, 0, ""); // controller/src/test_ormprepared.cpp:43
        reg_raw("", "/test_ormprepared_write", nullptr, nullptr, test_ormprepared_write, nullptr, 0, 0, 0, ""); // controller/src/test_ormprepared.cpp:72
        reg_raw("", "/test_parse_ini", nullptr, nullptr, test_parse_ini, nullptr, 0, 0, 0, ""); // controller/src/test_parse_ini.cpp:11
        reg_raw("", "/test_parse_fix", nullptr, nullptr, test_parse_fix, nullptr, 0, 0, 0, ""); // controller/src/test_parse_ini.cpp:135
        reg_raw("", "/test_fix_server_conf", nullptr, nullptr, test_fix_server_conf, nullptr, 0, 0, 0, ""); // controller/src/test_parse_ini.cpp:186
        reg_raw("", "/test_fix_orm_conf", nullptr, nullptr, test_fix_orm_conf, nullptr, 0, 0, 0, ""); // controller/src/test_parse_ini.cpp:242
        reg_raw("", "/cms/pglist", nullptr, nullptr, article_pg_list, nullptr, 0, 0, 0, ""); // controller/src/test_pg_crud.cpp:12
        reg_raw("", "/cms/pgshow", nullptr, nullptr, article_pg_show, nullptr, 0, 0, 0, ""); // controller/src/test_pg_crud.cpp:57
        reg_raw("", "/test_pzexcel", nullptr, nullptr, test_pzexcel, nullptr, 0, 0, 0, ""); // controller/src/test_pzexcel.cpp:13
        reg_raw("", "/test_pzexcel_p2", nullptr, nullptr, test_pzexcel_p2, nullptr, 0, 0, 0, ""); // controller/src/test_pzexcel_p2.cpp:162
        reg_raw("", "/test_pzjpg", nullptr, nullptr, test_pzjpg, nullptr, 0, 0, 0, ""); // controller/src/test_pzjpg.cpp:14
        reg_raw("", "/test_outjpg", nullptr, nullptr, test_outjpg, nullptr, 0, 0, 0, ""); // controller/src/test_pzjpg.cpp:53
        reg_raw("", "/test_showjpg", nullptr, nullptr, test_showjpg, nullptr, 0, 0, 0, ""); // controller/src/test_pzjpg.cpp:104
        reg_raw("", "/test_pzpng", nullptr, nullptr, test_pzpng, nullptr, 0, 0, 0, ""); // controller/src/test_pzpng.cpp:16
        reg_raw("", "/test_outpng", nullptr, nullptr, test_outpng, nullptr, 0, 0, 0, ""); // controller/src/test_pzpng.cpp:67
        reg_raw("", "/test_captcha", nullptr, nullptr, test_captcha, nullptr, 0, 0, 0, ""); // controller/src/test_pzpng.cpp:128
        reg_raw("", "/test_pzword", nullptr, nullptr, test_pzword, nullptr, 0, 0, 0, ""); // controller/src/test_pzword.cpp:13
        reg_raw("", "/test_pzzip", nullptr, nullptr, test_pzzip, nullptr, 0, 0, 0, ""); // controller/src/test_pzzip.cpp:51
        reg_raw("", "/redis/bench/sync", nullptr, nullptr, test_redis_bench_sync, nullptr, 0, 0, 0, ""); // controller/src/test_redis_bench.cpp:221
        reg_raw("", "/redis/bench/direct", nullptr, nullptr, test_redis_bench_direct, nullptr, 0, 0, 0, ""); // controller/src/test_redis_bench.cpp:492
        reg_raw("", "/redis/parse", nullptr, nullptr, test_redis_parse, nullptr, 0, 0, 0, ""); // controller/src/test_redis_client.cpp:58
        reg_raw("", "/redis/sync", nullptr, nullptr, test_redis_sync, nullptr, 0, 0, 0, ""); // controller/src/test_redis_client.cpp:151
        reg_raw("", "/redis/types/sync", nullptr, nullptr, test_redis_types_sync, nullptr, 0, 0, 0, ""); // controller/src/test_redis_types.cpp:1721
        reg_raw("", "/testmb_reverse", nullptr, nullptr, testmb_reverse, nullptr, 0, 0, 0, ""); // controller/src/test_reverse.cpp:10
        reg_raw("", "/test_sql_commit", nullptr, nullptr, test_sql_commit, nullptr, 0, 0, 0, ""); // controller/src/test_sql_commit.cpp:24
        reg_raw("", "/testsqljson", nullptr, nullptr, testsqljson, nullptr, 0, 0, 0, ""); // controller/src/test_sql_json.cpp:11
        reg_raw("", "/sqlquery", nullptr, nullptr, testsqlquery, nullptr, 0, 0, 0, ""); // controller/src/test_sql_query.cpp:23
        reg_raw("", "/cms/sqlist", nullptr, nullptr, article_sqlite_list, nullptr, 0, 0, 0, ""); // controller/src/test_sqlite_crud.cpp:13
        reg_raw("", "/cms/sqshow", nullptr, nullptr, article_sqlite_show, nullptr, 0, 0, 0, ""); // controller/src/test_sqlite_crud.cpp:62
        reg_raw("", "/test_svgchart", nullptr, nullptr, test_svgchart, nullptr, 0, 0, 0, ""); // controller/src/test_svgchart.cpp:23
        reg_raw("", "/test_svgstats", nullptr, nullptr, test_svgstats, nullptr, 0, 0, 0, ""); // controller/src/test_svgchart.cpp:1215
        reg_raw("", "/test_webpdf", nullptr, nullptr, test_webpdf, nullptr, 0, 0, 0, ""); // controller/src/test_webpdf.cpp:14
        reg_raw("", "/test_ttfpdf", nullptr, nullptr, test_otfpdf, nullptr, 0, 0, 0, ""); // controller/src/test_webpdf.cpp:153
        reg_raw("", "/test_table_linebreak", nullptr, nullptr, test_table_linebreak, nullptr, 0, 0, 0, ""); // controller/src/test_webpdf.cpp:296
        reg_raw("", "/testgetopenid", nullptr, nullptr, test_getopenid, nullptr, 0, 0, 0, ""); // controller/src/test_weixin.cpp:163
        reg_raw("", "/testweixinpay", nullptr, nullptr, test_weixinpay, nullptr, 0, 0, 0, ""); // controller/src/test_weixin.cpp:236
        reg_raw("", "/testweixinnative", nullptr, nullptr, test_weixin_native, nullptr, 0, 0, 0, ""); // controller/src/test_weixin.cpp:291
        reg_raw("", "/xcxgetphone", nullptr, nullptr, test_xcxgetphone, nullptr, 0, 0, 0, ""); // controller/src/test_weixin.cpp:452
        reg_raw("", "/testweixin_order_new", nullptr, nullptr, test_weixin_order_new, nullptr, 0, 0, 0, ""); // controller/src/test_weixin.cpp:631
        reg_raw("", "/testweixin_order_list", nullptr, nullptr, test_weixin_order_list, nullptr, 0, 0, 0, ""); // controller/src/test_weixin.cpp:716
        reg_raw("", "/testweixin_order_detail", nullptr, nullptr, test_weixin_order_detail, nullptr, 0, 0, 0, ""); // controller/src/test_weixin.cpp:724
        reg_raw("", "/testweixin_refund", nullptr, nullptr, test_weixin_refund, nullptr, 0, 0, 0, ""); // controller/src/test_weixin.cpp:748
        reg_raw("", "/testweixin_refund_query", nullptr, nullptr, test_weixin_refund_query, nullptr, 0, 0, 0, ""); // controller/src/test_weixin.cpp:815
        reg_raw("", "/testwxpaynative", nullptr, nullptr, test_wxpay_native, nullptr, 0, 0, 0, ""); // controller/src/test_wxpay.cpp:242
        reg_raw("", "/testwxpayjsapi", nullptr, nullptr, test_wxpay_jsapi, nullptr, 0, 0, 0, ""); // controller/src/test_wxpay.cpp:339
        reg_raw("", "/testwxpayapp", nullptr, nullptr, test_wxpay_app, nullptr, 0, 0, 0, ""); // controller/src/test_wxpay.cpp:417
        reg_raw("", "/testwxpayh5", nullptr, nullptr, test_wxpay_h5, nullptr, 0, 0, 0, ""); // controller/src/test_wxpay.cpp:434
        reg_raw("", "/testwxpayquery", nullptr, nullptr, test_wxpay_query, nullptr, 0, 0, 0, ""); // controller/src/test_wxpay.cpp:450
        reg_raw("", "/testwxpayclose", nullptr, nullptr, test_wxpay_close, nullptr, 0, 0, 0, ""); // controller/src/test_wxpay.cpp:468
        reg_raw("", "/wxpaydownloadcert", nullptr, nullptr, test_wxpay_download_cert, nullptr, 0, 0, 0, ""); // controller/src/test_wxpay.cpp:537
        reg_raw("", "/testwxpayrefund", nullptr, nullptr, test_wxpay_refund, nullptr, 0, 0, 0, ""); // controller/src/test_wxpay.cpp:700
        reg_raw("", "/testwxpayv2_order_new", nullptr, nullptr, testwxpayv2_order_new, nullptr, 0, 0, 0, ""); // controller/src/test_wxpay.cpp:819
        reg_raw("", "/testwxpayv2_order_list", nullptr, nullptr, testwxpayv2_order_list, nullptr, 0, 0, 0, ""); // controller/src/test_wxpay.cpp:896
        reg_raw("", "/testwxpayv2_order_detail", nullptr, nullptr, testwxpayv2_order_detail, nullptr, 0, 0, 0, ""); // controller/src/test_wxpay.cpp:906
        reg_raw("", "/testwxpayv2_refund", nullptr, nullptr, testwxpayv2_refund, nullptr, 0, 0, 0, ""); // controller/src/test_wxpay.cpp:933
        reg_raw("", "/testwxpayv2_refund_query", nullptr, nullptr, testwxpayv2_refund_query, nullptr, 0, 0, 0, ""); // controller/src/test_wxpay.cpp:1006
        reg_raw("", "/testwxpaycertislogin", nullptr, nullptr, testwxpaycert_islogin, nullptr, 0, 0, 0, ""); // controller/src/test_wxpayv3.cpp:82
        reg_raw("", "/testwxpay", nullptr, nullptr, testwxpay, nullptr, 0, 0, 0, ""); // controller/src/test_wxpayv3.cpp:425
        reg_raw("", "/testwxpayv3jsapi", nullptr, nullptr, testwxpayv3jsapi, nullptr, 0, 0, 0, ""); // controller/src/test_wxpayv3.cpp:525
        reg_raw("", "/testwxpaydownloadcert", testwxpaycert_islogin, nullptr, testwxpaydownloadcert, nullptr, 0, 0, 0, ""); // controller/src/test_wxpayv3.cpp:638
        reg_raw("", "/testwxpayv3_order_new", nullptr, nullptr, testwxpayv3_order_new, nullptr, 0, 0, 0, ""); // controller/src/test_wxpayv3.cpp:1007
        reg_raw("", "/testwxpayv3_order_list", nullptr, nullptr, testwxpayv3_order_list, nullptr, 0, 0, 0, ""); // controller/src/test_wxpayv3.cpp:1087
        reg_raw("", "/testwxpayv3_order_detail", nullptr, nullptr, testwxpayv3_order_detail, nullptr, 0, 0, 0, ""); // controller/src/test_wxpayv3.cpp:1097
        reg_raw("", "/testwxpayv3_refund", nullptr, nullptr, testwxpayv3_refund, nullptr, 0, 0, 0, ""); // controller/src/test_wxpayv3.cpp:1163
        reg_raw("", "/testwxpayv3_refund_query", nullptr, nullptr, testwxpayv3_refund_query, nullptr, 0, 0, 0, ""); // controller/src/test_wxpayv3.cpp:1234
        reg_raw("", "/testnotaddclienttaskpre", nullptr, nullptr, testaddclienttaskpre, nullptr, 0, 0, 0, ""); // controller/src/testaddclienttask.cpp:10
        reg_raw("", "/testaddclienttask", testaddclienttaskpre, nullptr, testaddclienttask, nullptr, 0, 0, 0, ""); // controller/src/testaddclienttask.cpp:18
        reg_raw("", "/executeclienttask", nullptr, nullptr, testexecuteclienttask, nullptr, 0, 0, 0, ""); // controller/src/testaddclienttask.cpp:38
        reg_raw("", "/ccmake", nullptr, nullptr, testcmake, nullptr, 0, 0, 0, ""); // controller/src/testcmake.cpp:8
        reg_raw("", "/ccauto", nullptr, nullptr, testcauto, nullptr, 0, 0, 0, ""); // controller/src/testcmake.cpp:16
        reg_raw("", "/testcommit", nullptr, nullptr, testcommit, nullptr, 0, 0, 0, ""); // controller/src/testcommit.cpp:9
        reg_raw("", "/api/user/message", nullptr, nullptr, testcors, nullptr, 0, 0, 0, ""); // controller/src/testcors.cpp:7
        reg_raw("", "/api/user/info", nullptr, nullptr, testcorssimple, nullptr, 0, 0, 0, ""); // controller/src/testcors.cpp:23
        reg_raw("", "/api/user/vary", nullptr, nullptr, testcorsvary, nullptr, 0, 0, 0, ""); // controller/src/testcors.cpp:42
        reg_raw("", "/testcowaitclient4", nullptr, nullptr, testhttpclient_cowait_php, nullptr, 0, 0, 0, ""); // controller/src/testcowaitclient.cpp:9
        reg_raw("", "/testcowaitclient1", nullptr, nullptr, testhttpclient_cowait_body, nullptr, 0, 0, 0, ""); // controller/src/testcowaitclient.cpp:40
        reg_raw("", "/testcowaitclient5", nullptr, nullptr, testhttpclient_cowait_post, nullptr, 0, 0, 0, ""); // controller/src/testcowaitclient.cpp:106
        reg_raw("", "/testcowaitclient2", nullptr, nullptr, testhttpclient_cowait_urls, nullptr, 0, 0, 0, ""); // controller/src/testcowaitclient.cpp:153
        reg_raw("", "/testcowaitclient3", nullptr, nullptr, testhttpclient_cowait_spawn, nullptr, 0, 0, 0, ""); // controller/src/testcowaitclient.cpp:189
        reg_raw("", "/testclientgetrange", nullptr, nullptr, testhttpclient_get_range, nullptr, 0, 0, 0, ""); // controller/src/testcowaitclient.cpp:218
        reg_raw("", "/downfilelist", nullptr, nullptr, testhttpclient_downfilelist, nullptr, 0, 0, 0, ""); // controller/src/testcowaitclient.cpp:261
        reg_raw("", "/downfilecontent", nullptr, nullptr, testhttpclient_getdownfile, nullptr, 0, 0, 0, ""); // controller/src/testcowaitclient.cpp:338
        reg_raw("", "/cms/login", csrf_issue, nullptr, articlelogin, nullptr, 0, 0, 0, ""); // controller/src/testcrud.cpp:83
        reg_raw("", "/cms/islogin", nullptr, nullptr, articleislogin, nullptr, 0, 0, 0, ""); // controller/src/testcrud.cpp:90
        reg_raw("", "/cms/loginpost", csrf_check, nullptr, articleloginpost, nullptr, 0, 0, 0, ""); // controller/src/testcrud.cpp:104
        reg_raw("", "/cms/list", nullptr, nullptr, articlelist, nullptr, 0, 0, 0, ""); // controller/src/testcrud.cpp:148
        reg_raw("", "/cms/show", nullptr, nullptr, articleshow, nullptr, 0, 0, 0, ""); // controller/src/testcrud.cpp:200
        reg_raw("", "/cms/edit", cms_form_guard, nullptr, articleedit, nullptr, 0, 0, 0, ""); // controller/src/testcrud.cpp:216
        reg_raw("", "/cms/editpost", cms_write_guard, nullptr, articleeditpost, nullptr, 0, 0, 0, ""); // controller/src/testcrud.cpp:233
        reg_raw("", "/cms/add", cms_form_guard, nullptr, articleadd, nullptr, 0, 0, 0, ""); // controller/src/testcrud.cpp:277
        reg_raw("", "/cms/addpost", cms_write_guard, nullptr, articleaddpost, nullptr, 0, 0, 0, ""); // controller/src/testcrud.cpp:284
        reg_raw("", "/cms/delete", cms_write_guard, nullptr, articledelete, nullptr, 0, 0, 0, ""); // controller/src/testcrud.cpp:332
        reg_raw("", "/cms/prepost", cms_write_guard, nullptr, articleprepost, nullptr, 0, 0, 0, ""); // controller/src/testcrud.cpp:368
        reg_raw("", "/cms/preselect", articleislogin, nullptr, articlepreselect, nullptr, 0, 0, 0, ""); // controller/src/testcrud.cpp:417
        reg_raw("", "/dpshadow", nullptr, nullptr, testdpshadowshort, nullptr, 0, 0, 0, ""); // controller/src/testdepthprobe.cpp:8
        reg_raw("", "/dpshadow/sub", nullptr, nullptr, testdpshadowexact, nullptr, 0, 0, 0, ""); // controller/src/testdepthprobe.cpp:15
        reg_raw("", "/dp6/a/b/c/d/e", nullptr, nullptr, testdpprobedepth6, nullptr, 0, 0, 0, ""); // controller/src/testdepthprobe.cpp:22
        reg_urlpath("", "/dp6/a/b/c/d/e", {"", "", "", "", "", "", "tail"}); // controller/src/testdepthprobe.cpp:22
        reg_raw("", "/dp7/a/b/c/d/e/f", nullptr, nullptr, testdpprobedepth7, nullptr, 0, 0, 0, ""); // controller/src/testdepthprobe.cpp:30
        reg_urlpath("", "/dp7/a/b/c/d/e/f", {"", "", "", "", "", "", "", "tail"}); // controller/src/testdepthprobe.cpp:30
        reg_raw("", "/testuser/info", nullptr, nullptr, testdpuserinfo2, nullptr, 0, 0, 0, ""); // controller/src/testdepthprobe.cpp:38
        reg_urlpath("", "/testuser/info", {"", "", "userid", "groupid"}); // controller/src/testdepthprobe.cpp:38
        reg_raw("", "/downloadfileauth", nullptr, nullptr, downloadfileauthmethod, nullptr, 0, 0, 0, ""); // controller/src/testdownloadauth.cpp:7
        reg_raw("", "/testfieldnum", nullptr, nullptr, testfieldnum, nullptr, 0, 0, 0, ""); // controller/src/testfield_num.cpp:11
        reg_raw("", "/fx/preonly", nullptr, nullptr, testfxpreonly, nullptr, 0, 0, 0, ""); // controller/src/testflowstack.cpp:70
        reg_raw("", "/fx/guarded", testfxpreonly, nullptr, testfxguarded, nullptr, 0, 0, 0, ""); // controller/src/testflowstack.cpp:80
        reg_raw("", "/fx/a", nullptr, nullptr, testfxa, nullptr, 0, 0, 0, ""); // controller/src/testflowstack.cpp:90
        reg_raw("", "/fx/b", nullptr, nullptr, testfxb, nullptr, 0, 0, 0, ""); // controller/src/testflowstack.cpp:126
        reg_raw("", "/fx/c", nullptr, nullptr, testfxc, nullptr, 0, 0, 0, ""); // controller/src/testflowstack.cpp:140
        reg_raw("", "/fx/d", nullptr, nullptr, testfxd, nullptr, 0, 0, 0, ""); // controller/src/testflowstack.cpp:150
        reg_raw("", "/fx/plain", nullptr, nullptr, testfxplain, nullptr, 0, 0, 0, ""); // controller/src/testflowstack.cpp:159
        reg_raw("", "/fx/loop", nullptr, nullptr, testfxloop, nullptr, 0, 0, 0, ""); // controller/src/testflowstack.cpp:168
        reg_raw("", "/fx/gone", nullptr, nullptr, testfxgone, nullptr, 0, 0, 0, ""); // controller/src/testflowstack.cpp:179
        reg_raw("", "/fx/exit", nullptr, nullptr, testfxexit, nullptr, 0, 0, 0, ""); // controller/src/testflowstack.cpp:190
        reg_raw("", "/fx/depa", nullptr, nullptr, testfxdepa, nullptr, 0, 0, 0, ""); // controller/src/testflowstack.cpp:201
        reg_raw("", "/fx/depb", nullptr, nullptr, testfxdepb, nullptr, 0, 0, 0, ""); // controller/src/testflowstack.cpp:218
        reg_raw("", "/fx/sync_push_coro", nullptr, nullptr, testfxsyncpushcoro, nullptr, 0, 0, 0, ""); // controller/src/testflowstack.cpp:263
        reg_raw("", "/fx/coro_pre_sync", nullptr, testfxcoropre, testfxcoropresync, nullptr, 0, 0, 0, ""); // controller/src/testflowstack.cpp:296
        reg_raw("", "/fx/mix_chain", nullptr, nullptr, testfxmixchain_sync, nullptr, 0, 0, 0, ""); // controller/src/testflowstack.cpp:312
        reg_raw("", "/fx/mix_tail", nullptr, nullptr, testfxmixchain_tail, nullptr, 0, 0, 0, ""); // controller/src/testflowstack.cpp:330
        reg_raw("", "/fx/exc/sync_reg", nullptr, nullptr, testfxexc_sync_reg, nullptr, 0, 0, 0, ""); // controller/src/testflowstack.cpp:343
        reg_raw("", "/fx/exc/sync_pre", nullptr, nullptr, testfxexc_sync_pre, nullptr, 0, 0, 0, ""); // controller/src/testflowstack.cpp:353
        reg_raw("", "/fx/exc/sync_pre_reg", testfxexc_sync_pre, nullptr, testfxexc_sync_pre_reg, nullptr, 0, 0, 0, ""); // controller/src/testflowstack.cpp:363
        reg_raw("", "/fx/exc/coro_pre_reg", nullptr, testfxexc_coro_pre, testfxexc_coro_pre_reg, nullptr, 0, 0, 0, ""); // controller/src/testflowstack.cpp:392
        reg_raw("", "/fx/exc/reject503", nullptr, testfxexc_reject503_pre, testfxexc_reject503, nullptr, 0, 0, 0, ""); // controller/src/testflowstack.cpp:425
        reg_raw("", "/fx/exc/after503", nullptr, nullptr, testfxexc_after503, nullptr, 0, 0, 0, ""); // controller/src/testflowstack.cpp:435
        reg_raw("", "/fx/lane/b", nullptr, nullptr, testfxlaneb, nullptr, 0, 0, 0, ""); // controller/src/testflowstack.cpp:488
        reg_raw("", "/fx/lane/read", nullptr, nullptr, testfxlaneread, nullptr, 0, 0, 0, ""); // controller/src/testflowstack.cpp:522
        reg_raw("", "/fx/loop/slow", nullptr, nullptr, testfxloopslow, nullptr, 0, 0, 0, ""); // controller/src/testflowstack.cpp:642
        reg_raw("", "/fxlooptick", nullptr, nullptr, testfxlooptick, nullptr, 0, 0, 0, ""); // controller/src/testflowstack.cpp:681
        reg_raw("", "/tformpost", nullptr, nullptr, testurlencoded, nullptr, 0, 0, 0, ""); // controller/src/testformpost.cpp:10
        reg_raw("", "/tfilepost", nullptr, nullptr, testformmultipart, nullptr, 0, 0, 0, ""); // controller/src/testformpost.cpp:38
        reg_raw("", "/tjsonpost", nullptr, nullptr, testformjsonpost, nullptr, 0, 0, 0, ""); // controller/src/testformpost.cpp:77
        reg_raw("", "/txmlupload", nullptr, nullptr, testformxmlpost, nullptr, 0, 0, 0, ""); // controller/src/testformpost.cpp:109
        reg_raw("", "/addpostfile", nullptr, nullptr, testuploadpostfile, nullptr, 0, 0, 0, ""); // controller/src/testformpost.cpp:130
        reg_raw("", "/hellobusy", nullptr, nullptr, testhellobusy, nullptr, 0, 0, 0, ""); // controller/src/testhello.cpp:12
        reg_raw("", "/testhttpclient1", nullptr, nullptr, testhttpclient_get_body, nullptr, 0, 0, 0, ""); // controller/src/testhttpclient.cpp:7
        reg_raw("", "/testhttpclient3", nullptr, nullptr, testhttpclient_get_timebody, nullptr, 0, 0, 0, ""); // controller/src/testhttpclient.cpp:22
        reg_raw("", "/testhttpclient2", nullptr, nullptr, testhttpclient_get_file, nullptr, 0, 0, 0, ""); // controller/src/testhttpclient.cpp:37
        reg_raw("", "/testipsearch", nullptr, nullptr, testipsearch, nullptr, 0, 0, 0, ""); // controller/src/testipsearch.cpp:8
        reg_raw("", "/ipsearchget", nullptr, nullptr, testipsearchget, nullptr, 0, 0, 0, ""); // controller/src/testipsearch.cpp:20
        reg_raw("", "/testjson", nullptr, nullptr, testjson, nullptr, 0, 0, 0, ""); // controller/src/testjson.cpp:8
        reg_raw("", "/test_requst", nullptr, nullptr, test_requst, nullptr, 0, 0, 0, ""); // controller/src/testjson.cpp:22
        reg_raw("", "/testjsonreflect", nullptr, nullptr, testjsonreflect, nullptr, 0, 0, 0, ""); // controller/src/testjsonreflect.cpp:9
        reg_raw("", "/testjwt", nullptr, nullptr, testjwt, nullptr, 0, 0, 0, ""); // controller/src/testjwt.cpp:17
        reg_raw("", "/testmarkdown2html", nullptr, nullptr, testmarkdown2html, nullptr, 0, 0, 0, ""); // controller/src/testmarkdown.cpp:8
        reg_raw("", "/mfromjson", nullptr, nullptr, testmodelfromjson, nullptr, 0, 0, 0, ""); // controller/src/testmodelfromjson.cpp:10
        reg_raw("", "/testtestmoneynum", nullptr, nullptr, testtestmoneynum, nullptr, 0, 0, 0, ""); // controller/src/testmoney_num.cpp:7
        reg_raw("", "/minsert", nullptr, nullptr, testmysqlinsert, nullptr, 0, 0, 0, ""); // controller/src/testmysqlinsert.cpp:11
        reg_raw("", "/mpagebar", nullptr, nullptr, testmysqlpagebar, nullptr, 0, 0, 0, ""); // controller/src/testmysqlinsert.cpp:48
        reg_raw("", "/testormcache", nullptr, nullptr, testormcache, nullptr, 0, 0, 0, ""); // controller/src/testormcache.cpp:9
        reg_raw("", "/testormcacheb", nullptr, nullptr, testormcacheb, nullptr, 0, 0, 0, ""); // controller/src/testormcache.cpp:39
        reg_raw("", "/testormcachec", nullptr, nullptr, testormcachec, nullptr, 0, 0, 0, ""); // controller/src/testormcache.cpp:69
        reg_raw("", "/testormcache_d", nullptr, nullptr, testormcache_d, nullptr, 0, 0, 0, ""); // controller/src/testormcache.cpp:137
        reg_urlpath("", "/testormcache_d", {"", "aid"}); // controller/src/testormcache.cpp:137
        reg_raw("", "/testormcache_d_invalidate", nullptr, nullptr, testormcache_d_invalidate, nullptr, 0, 0, 0, ""); // controller/src/testormcache.cpp:185
        reg_urlpath("", "/testormcache_d_invalidate", {"", "aid"}); // controller/src/testormcache.cpp:185
        reg_raw("", "/testormcache_e", nullptr, nullptr, testormcache_e, nullptr, 0, 0, 0, ""); // controller/src/testormcache.cpp:220
        reg_urlpath("", "/testormcache_e", {"", "aid"}); // controller/src/testormcache.cpp:220
        reg_raw("", "/testormcache_f", nullptr, nullptr, testormcache_f, nullptr, 0, 0, 0, ""); // controller/src/testormcache.cpp:297
        reg_raw("", "/testormclient", nullptr, nullptr, testormclient, nullptr, 0, 0, 0, ""); // controller/src/testormclient.cpp:10
        reg_raw("", "/testpinyin", nullptr, nullptr, testpinyin, nullptr, 0, 0, 0, ""); // controller/src/testpinyin.cpp:8
        reg_raw("", "/testpinyin_loaded", nullptr, nullptr, testpinyin_loaded, nullptr, 0, 0, 0, ""); // controller/src/testpinyin.cpp:29
        reg_raw("", "/testcache", nullptr, nullptr, testpzcache, nullptr, 0, 0, 0, ""); // controller/src/testpzcache.cpp:9
        reg_raw("", "/testshowcache", nullptr, nullptr, testshowcache, nullptr, 0, 0, 0, ""); // controller/src/testpzcache.cpp:50
        reg_raw("", "/testqrcode", nullptr, nullptr, testqrcode, nullptr, 0, 0, 0, ""); // controller/src/testqrcode.cpp:13
        reg_raw("", "/testrand", nullptr, nullptr, testrand, nullptr, 0, 0, 0, ""); // controller/src/testrand.cpp:7
        reg_raw("", "/user/info", nullptr, nullptr, testrestfulpath, nullptr, 0, 0, 0, ""); // controller/src/testrestfulpath.cpp:5
        reg_urlpath("", "/user/info", {"", "", "userid"}); // controller/src/testrestfulpath.cpp:5
        reg_raw("", "/user/profile", nullptr, nullptr, testrestfulprofilepath, nullptr, 0, 0, 0, ""); // controller/src/testrestfulpath.cpp:14
        reg_urlpath("", "/user/profile", {"", "", "userid", "pathid"}); // controller/src/testrestfulpath.cpp:14
        reg_raw("", "/testsendmaildo", nullptr, nullptr, testsendmaildo, nullptr, 0, 0, 0, ""); // controller/src/testsendmail.cpp:30
        reg_raw("", "/testsetsession", nullptr, nullptr, testsetsession, nullptr, 0, 0, 0, ""); // controller/src/testsessionid.cpp:7
        reg_raw("", "/testshowsession", nullptr, nullptr, testshowsession, nullptr, 0, 0, 0, ""); // controller/src/testsessionid.cpp:36
        reg_raw("", "/testsiteid", nullptr, nullptr, testsiteid, nullptr, 0, 0, 0, ""); // controller/src/testsiteid.cpp:7
        reg_raw("", "/testsitepath", nullptr, nullptr, testsitepath, nullptr, 0, 0, 0, ""); // controller/src/testsitepath.cpp:7
        reg_raw("", "/testsoftremove", nullptr, nullptr, testsoftremove, nullptr, 0, 0, 0, ""); // controller/src/testsoft_remove.cpp:8
        reg_raw("", "/mtuple", nullptr, nullptr, testsqltuple, nullptr, 0, 0, 0, ""); // controller/src/testsqltuple.cpp:23
        reg_raw("", "/teststr2int", nullptr, nullptr, teststr2int, nullptr, 0, 0, 0, ""); // controller/src/teststr2int.cpp:10
        reg_raw("", "/teststr_join", nullptr, nullptr, teststrjoin, nullptr, 0, 0, 0, ""); // controller/src/teststr_join.cpp:10
        reg_raw("", "/teststr_trim", nullptr, nullptr, teststrtrim, nullptr, 0, 0, 0, ""); // controller/src/teststr_trim.cpp:10
        reg_raw("", "/teststrip_html", nullptr, nullptr, teststrip_html, nullptr, 0, 0, 0, ""); // controller/src/teststrip_html.cpp:8
        reg_raw("", "/testtotree", nullptr, nullptr, testtotree, nullptr, 0, 0, 0, ""); // controller/src/testto_tree.cpp:7
        reg_raw("", "/plaintext", nullptr, nullptr, nullptr, techempowerplaintext, 0, 0, 0, ""); // controller/src/techempower.cpp:17
        reg_raw("", "/json", nullptr, nullptr, nullptr, techempowerjson, 0, 0, 0, ""); // controller/src/techempower.cpp:26
        reg_raw("", "/db", nullptr, nullptr, nullptr, techempowerdb, 0, 0, 0, ""); // controller/src/techempower.cpp:37
        reg_raw("", "/queries", nullptr, nullptr, nullptr, techempowerqueries, 0, 0, 0, ""); // controller/src/techempower.cpp:52
        reg_raw("", "/fortunes", nullptr, nullptr, nullptr, techempowerfortunes, 0, 0, 0, ""); // controller/src/techempower.cpp:82
        reg_raw("", "/updates", nullptr, nullptr, nullptr, techempowerupdates, 0, 0, 0, ""); // controller/src/techempower.cpp:114
        reg_raw("", "/cached-queries", nullptr, nullptr, nullptr, techempowercached_queries, 0, 0, 0, ""); // controller/src/techempower.cpp:151
        reg_raw("", "/cached-db", nullptr, nullptr, nullptr, techempowercached_db, 0, 0, 0, ""); // controller/src/techempower.cpp:212
        reg_raw("", "/testalipayapp", nullptr, nullptr, nullptr, test_alipay_app, 0, 0, 0, ""); // controller/src/test_alipay.cpp:789
        reg_raw("", "/testalipaypage", nullptr, nullptr, nullptr, test_alipay_page, 0, 0, 0, ""); // controller/src/test_alipay.cpp:914
        reg_raw("", "/testalipayfront", nullptr, nullptr, nullptr, test_alipay_front, 0, 0, 0, ""); // controller/src/test_alipay.cpp:977
        reg_raw("", "/testalipayorders", nullptr, nullptr, nullptr, test_alipay_orders, 0, 0, 0, ""); // controller/src/test_alipay.cpp:1051
        reg_raw("", "/testalipayaquery", nullptr, nullptr, nullptr, test_alipay_aquery, 0, 0, 0, ""); // controller/src/test_alipay.cpp:1104
        reg_raw("", "/alipaynotify", nullptr, nullptr, nullptr, test_alipay_notify, 0, 0, 0, ""); // controller/src/test_alipay.cpp:1260
        reg_raw("", "/alipayreturn", nullptr, nullptr, nullptr, test_alipay_return, 0, 0, 0, ""); // controller/src/test_alipay.cpp:1317
        reg_raw("", "/test_chunked_async", nullptr, nullptr, nullptr, test_chunked_async, 0, 0, 0, ""); // controller/src/test_chunked.cpp:98
        reg_raw("", "/testcohandle", nullptr, nullptr, nullptr, test_co_handle, 0, 0, 0, ""); // controller/src/test_co_handle.cpp:8
        reg_raw("", "/test_cols_co", nullptr, nullptr, nullptr, test_cols_co, 0, 0, 0, ""); // controller/src/test_cols.cpp:113
        reg_raw("", "/test_leftjoin", nullptr, nullptr, nullptr, test_leftjoin, 0, 0, 0, ""); // controller/src/test_cols.cpp:172
        reg_raw("", "/test_customstruct", nullptr, nullptr, nullptr, test_customstruct, 0, 0, 0, ""); // controller/src/test_customstruct.cpp:25
        reg_raw("", "/deepseek_async", nullptr, nullptr, nullptr, test_deepseek_async, 0, 0, 0, ""); // controller/src/test_deepseekapi.cpp:103
        reg_raw("", "/deepseek_sse", nullptr, nullptr, nullptr, test_deepseek_sse, 0, 0, 0, ""); // controller/src/test_deepseekapi.cpp:193
        reg_raw("", "/deepseek_chunk", nullptr, nullptr, nullptr, test_deepseek_chunk, 0, 0, 0, ""); // controller/src/test_deepseekapi.cpp:298
        reg_raw("", "/echoraw", nullptr, nullptr, nullptr, arena_echo, 0, 0, 0, ""); // controller/src/test_echoraw.cpp:8
        reg_raw("", "/spec", nullptr, nullptr, nullptr, arena_spec, 0, 0, 0, ""); // controller/src/test_echoraw.cpp:34
        reg_raw("", "/test_httppeersend_async", nullptr, nullptr, nullptr, test_httppeersend_async, 0, 0, 0, ""); // controller/src/test_httppeersend.cpp:98
        reg_raw("", "/test_leftjoinlimit", nullptr, nullptr, nullptr, test_leftjoinlimit, 0, 0, 0, ""); // controller/src/test_leftjoin.cpp:25
        reg_raw("", "/test_leftjoinfull", nullptr, nullptr, nullptr, test_leftjoinfull, 0, 0, 0, ""); // controller/src/test_leftjoin.cpp:56
        reg_raw("", "/comaskprehas", test_mask_pre, nullptr, nullptr, test_comaskprehas, 1235, 20, 5, "测试名称"); // controller/src/test_maskcode.cpp:37
        reg_raw("", "/test_mqtt_client", nullptr, nullptr, nullptr, test_mqtt_client, 0, 0, 0, ""); // controller/src/test_mqtt_client.cpp:290
        reg_raw("", "/test_mqtt_tick_push", nullptr, nullptr, nullptr, test_mqtt_tick_push, 0, 0, 0, ""); // controller/src/test_mqtt_client.cpp:380
        reg_raw("", "/test_mqtt_tick_push_co", nullptr, nullptr, nullptr, test_mqtt_tick_push_co, 0, 0, 0, ""); // controller/src/test_mqtt_client.cpp:499
        reg_raw("", "/start_mqtt_loop", nullptr, nullptr, nullptr, start_mqtt_loop, 0, 0, 0, ""); // controller/src/test_mqtt_client.cpp:628
        reg_raw("", "/stop_mqtt_loop", nullptr, nullptr, nullptr, stop_mqtt_loop, 0, 0, 0, ""); // controller/src/test_mqtt_client.cpp:754
        reg_raw("", "/list_mqtt_loop", nullptr, nullptr, nullptr, list_mqtt_loop, 0, 0, 0, ""); // controller/src/test_mqtt_client.cpp:791
        reg_raw("", "/testormhello", nullptr, nullptr, nullptr, testormhello, 0, 0, 0, ""); // controller/src/test_orm.cpp:7
        reg_raw("", "/test_ormfk_co", nullptr, nullptr, nullptr, test_ormfk_co, 0, 0, 0, ""); // controller/src/test_ormfk.cpp:113
        reg_raw("", "/test_ormprepared_co", nullptr, nullptr, nullptr, test_ormprepared_co, 0, 0, 0, ""); // controller/src/test_ormprepared.cpp:145
        reg_raw("", "/test_ormprepared_appendco", nullptr, nullptr, nullptr, test_ormprepared_appendco, 0, 0, 0, ""); // controller/src/test_ormprepared.cpp:175
        reg_raw("", "/stresshello", nullptr, nullptr, nullptr, stresshello, 0, 0, 0, ""); // controller/src/test_ormprepared.cpp:248
        reg_raw("", "/redis/bench/async", nullptr, nullptr, nullptr, test_redis_bench_async, 0, 0, 0, ""); // controller/src/test_redis_bench.cpp:269
        reg_raw("", "/redis/bench/async_concurrent", nullptr, nullptr, nullptr, test_redis_bench_async_concurrent, 0, 0, 0, ""); // controller/src/test_redis_bench.cpp:317
        reg_raw("", "/redis/bench/pool", nullptr, nullptr, nullptr, test_redis_bench_pool, 0, 0, 0, ""); // controller/src/test_redis_bench.cpp:442
        reg_raw("", "/redis/bench/ioc_probe", nullptr, nullptr, nullptr, test_ioc_probe, 0, 0, 0, ""); // controller/src/test_redis_bench.cpp:550
        reg_raw("", "/redis/bench/async_profile", nullptr, nullptr, nullptr, test_async_profile, 0, 0, 0, ""); // controller/src/test_redis_bench.cpp:619
        reg_raw("", "/redis/pool", nullptr, nullptr, nullptr, test_redis_pool, 0, 0, 0, ""); // controller/src/test_redis_client.cpp:108
        reg_raw("", "/redis/pubsub", nullptr, nullptr, nullptr, test_redis_pubsub, 0, 0, 0, ""); // controller/src/test_redis_client.cpp:208
        reg_raw("", "/redis/hardfix", nullptr, nullptr, nullptr, test_redis_hardfix, 0, 0, 0, ""); // controller/src/test_redis_client.cpp:1480
        reg_raw("", "/redis/types", nullptr, nullptr, nullptr, test_redis_types, 0, 0, 0, ""); // controller/src/test_redis_types.cpp:1320
        reg_raw("", "/test_rpcclient", nullptr, nullptr, nullptr, test_rpcclient, 0, 0, 0, ""); // controller/src/test_rpc_handle.cpp:10
        reg_raw("", "/test_rpcclientssl", nullptr, nullptr, nullptr, test_rpcclientssl, 0, 0, 0, ""); // controller/src/test_rpc_handle.cpp:26
        reg_raw("", "/test_rpcserver", nullptr, nullptr, nullptr, test_rpcserver, 0, 0, 0, ""); // controller/src/test_rpc_handle.cpp:42
        reg_raw("", "/test_rpc_chunkc", nullptr, nullptr, nullptr, test_rpc_chunkc, 0, 0, 0, ""); // controller/src/test_rpc_handle.cpp:52
        reg_raw("", "/test_rpc_chunks", nullptr, nullptr, nullptr, test_rpc_chunks, 0, 0, 0, ""); // controller/src/test_rpc_handle.cpp:75
        reg_raw("", "/test_rpc_binary", nullptr, nullptr, nullptr, test_rpc_binary, 0, 0, 0, ""); // controller/src/test_rpc_handle.cpp:83
        reg_raw("", "/test_rpc_binary_echo", nullptr, nullptr, nullptr, test_rpc_binary_echo, 0, 0, 0, ""); // controller/src/test_rpc_handle.cpp:98
        reg_raw("", "/test_socket_client", nullptr, nullptr, nullptr, test_socket_client, 0, 0, 0, ""); // controller/src/test_socket_handle.cpp:10
        reg_raw("", "/co_sql_commit", nullptr, nullptr, nullptr, test_co_sql_commit, 0, 0, 0, ""); // controller/src/test_sql_commit.cpp:222
        reg_raw("", "/co_sql_orm", nullptr, nullptr, nullptr, test_co_sql_orm, 0, 0, 0, ""); // controller/src/test_sql_commit.cpp:362
        reg_raw("", "/co_sqlquery", nullptr, nullptr, nullptr, test_co_sqlquery, 0, 0, 0, ""); // controller/src/test_sql_query.cpp:78
        reg_raw("", "/test_websocket_client", nullptr, nullptr, nullptr, test_websocket_client, 0, 0, 0, ""); // controller/src/test_websocket_handle.cpp:9
        reg_raw("", "/xcxnotify", nullptr, nullptr, nullptr, test_xcxnotify, 0, 0, 0, ""); // controller/src/test_weixin.cpp:370
        reg_raw("", "/wxpaynotify", nullptr, nullptr, nullptr, test_wxpay_notify, 0, 0, 0, ""); // controller/src/test_wxpay.cpp:484
        reg_raw("", "/testwxpaynative_co", nullptr, nullptr, nullptr, test_wxpay_native_co, 0, 0, 0, ""); // controller/src/test_wxpay.cpp:555
        reg_raw("", "/testwxpayjsapi_co", nullptr, nullptr, nullptr, test_wxpay_jsapi_co, 0, 0, 0, ""); // controller/src/test_wxpay.cpp:622
        reg_raw("", "/testwxpayv2_order_new_co", nullptr, nullptr, nullptr, testwxpayv2_order_new_co, 0, 0, 0, ""); // controller/src/test_wxpay.cpp:1035
        reg_raw("", "/testwxpayv2_refund_co", nullptr, nullptr, nullptr, testwxpayv2_refund_co, 0, 0, 0, ""); // controller/src/test_wxpay.cpp:1111
        reg_raw("", "/testwxpayv2_refund_query_co", nullptr, nullptr, nullptr, testwxpayv2_refund_query_co, 0, 0, 0, ""); // controller/src/test_wxpay.cpp:1176
        reg_raw("", "/testwxpaycertislogin_co", nullptr, nullptr, nullptr, testwxpaycert_islogin_co, 0, 0, 0, ""); // controller/src/test_wxpayv3.cpp:91
        reg_raw("", "/testwxpaydownloadcert_co", nullptr, testwxpaycert_islogin_co, nullptr, testwxpaydownloadcert_co, 0, 0, 0, ""); // controller/src/test_wxpayv3.cpp:700
        reg_raw("", "/testwxpayv3native_co", nullptr, nullptr, nullptr, testwxpayv3native_co, 0, 0, 0, ""); // controller/src/test_wxpayv3.cpp:757
        reg_raw("", "/testwxpayv3jsapi_co", nullptr, nullptr, nullptr, testwxpayv3jsapi_co, 0, 0, 0, ""); // controller/src/test_wxpayv3.cpp:849
        reg_raw("", "/testwxpayv3_order_new_co", nullptr, nullptr, nullptr, testwxpayv3_order_new_co, 0, 0, 0, ""); // controller/src/test_wxpayv3.cpp:1262
        reg_raw("", "/testwxpayv3_order_query_co", nullptr, nullptr, nullptr, testwxpayv3_order_query_co, 0, 0, 0, ""); // controller/src/test_wxpayv3.cpp:1341
        reg_raw("", "/testwxpayv3_order_status", nullptr, nullptr, nullptr, testwxpayv3_order_status, 0, 0, 0, ""); // controller/src/test_wxpayv3.cpp:1396
        reg_raw("", "/testwxpayv3_refund_co", nullptr, nullptr, nullptr, testwxpayv3_refund_co, 0, 0, 0, ""); // controller/src/test_wxpayv3.cpp:1412
        reg_raw("", "/ordernotify", nullptr, nullptr, nullptr, test_wxpay_v3_notify, 0, 0, 0, ""); // controller/src/test_wxpayv3.cpp:1480
        reg_raw("", "/testcowaitclient21", nullptr, nullptr, nullptr, testhttpclient21_cowait_body, 0, 0, 0, ""); // controller/src/testcowaitclient.cpp:62
        reg_raw("", "/testcowaitclient22", nullptr, nullptr, nullptr, testhttpclient22_cowait_body, 0, 0, 0, ""); // controller/src/testcowaitclient.cpp:84
        reg_raw("", "/fx/coro", nullptr, nullptr, nullptr, testfxcoro, 0, 0, 0, ""); // controller/src/testflowstack.cpp:232
        reg_raw("", "/fx/coroa", nullptr, nullptr, nullptr, testfxcoroa, 0, 0, 0, ""); // controller/src/testflowstack.cpp:243
        reg_raw("", "/fx/corob", nullptr, nullptr, nullptr, testfxcorob, 0, 0, 0, ""); // controller/src/testflowstack.cpp:254
        reg_raw("", "/fx/coroc", nullptr, nullptr, nullptr, testfxcoroc, 0, 0, 0, ""); // controller/src/testflowstack.cpp:274
        reg_raw("", "/fx/coro_pre", nullptr, nullptr, nullptr, testfxcoropre, 0, 0, 0, ""); // controller/src/testflowstack.cpp:288
        reg_raw("", "/fx/mix_coro", nullptr, nullptr, nullptr, testfxmixchain_coro, 0, 0, 0, ""); // controller/src/testflowstack.cpp:321
        reg_raw("", "/fx/exc/coro_reg", nullptr, nullptr, nullptr, testfxexc_coro_reg, 0, 0, 0, ""); // controller/src/testflowstack.cpp:372
        reg_raw("", "/fx/exc/coro_pre", nullptr, nullptr, nullptr, testfxexc_coro_pre, 0, 0, 0, ""); // controller/src/testflowstack.cpp:382
        reg_raw("", "/fx/exc/coro_unknown", nullptr, nullptr, nullptr, testfxexc_coro_unknown, 0, 0, 0, ""); // controller/src/testflowstack.cpp:401
        reg_raw("", "/fx/exc/reject503_pre", nullptr, nullptr, nullptr, testfxexc_reject503_pre, 0, 0, 0, ""); // controller/src/testflowstack.cpp:416
        reg_raw("", "/fx/lane/a", nullptr, nullptr, nullptr, testfxlanea, 0, 0, 0, ""); // controller/src/testflowstack.cpp:573
        reg_raw("", "/fx/lane/rejectonce", nullptr, nullptr, nullptr, testfxlanerejectonce, 0, 0, 0, ""); // controller/src/testflowstack.cpp:621
        reg_raw("", "/hello", nullptr, nullptr, nullptr, testhello, 0, 0, 0, ""); // controller/src/testhello.cpp:5
        reg_raw("", "/delay", nullptr, nullptr, nullptr, arena_delay, 0, 0, 0, ""); // controller/src/testhello.cpp:22
        reg_urlpath("", "/delay", {"", "ms"}); // controller/src/testhello.cpp:22
        reg_raw("", "/testiocaffinity", nullptr, nullptr, nullptr, test_ioc_affinity, 0, 0, 0, ""); // controller/src/testiocaffinity.cpp:12
        reg_raw("", "/testcosendmaildo", nullptr, nullptr, nullptr, test_co_sendmaildo, 0, 0, 0, ""); // controller/src/testsendmail.cpp:84
        reg_raw("saas.com", "/testcohandle", nullptr, nullptr, nullptr, saas::test_co_handle, 0, 0, 0, ""); // controller/src/saas.com/test_co_handle.cpp:10

    }

}

#endif
