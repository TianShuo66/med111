#include "voice_dict.h"
#include <string.h>
#include <esp_attr.h>

/*============================================================================
 * Med-Vortex 本地语音字典实现
 * 所有数据存放在 PSRAM (EXT_RAM_ATTR)
 *============================================================================*/

/* ==== UserMap: 医护人员映射表 ==== */
const EXT_RAM_ATTR med_user_entry_t g_user_map[] = {
    { 1001, "张伟",   2 },
    { 1002, "李芳",   2 },
    { 1003, "王磊",   1 },
    { 1004, "刘洋",   1 },
    { 1005, "陈静",   2 },
    { 1006, "赵敏",   1 },
    { 1007, "孙涛",   1 },
    { 1008, "周婷",   2 },
    { 1009, "吴凯",   1 },
    { 1010, "郑丽",   1 },
    { 1011, "冯强",   1 },
    { 1012, "何佳",   2 },
    { 1013, "马超",   1 },
    { 1014, "林燕",   1 },
    { 1015, "黄明",   2 },
    { 1016, "曹颖",   1 },
    { 1017, "谢飞",   1 },
    { 1018, "邓琳",   2 },
    { 1019, "韩波",   1 },
    { 1020, "唐瑶",   1 },
};
const size_t g_user_map_size = sizeof(g_user_map) / sizeof(g_user_map[0]);

const med_user_entry_t* med_user_lookup(uint16_t user_id)
{
    for (size_t i = 0; i < g_user_map_size; i++) {
        if (g_user_map[i].user_id == user_id) {
            return &g_user_map[i];
        }
    }
    return NULL;
}

/* ==== ItemMap: 医疗耗材品名映射 (≥50种) ==== */
const EXT_RAM_ATTR med_item_entry_t g_item_map[] = {
    /* -- 普通耗材 -- */
    {  1, "一次性注射器",       "yicixingzhusheqi",     0 },
    {  2, "输液器",             "shuyeqi",              0 },
    {  3, "静脉留置针",         "jingmailiuzhizhen",    0 },
    {  4, "医用胶带",           "yiyongjiaodai",        0 },
    {  5, "无菌纱布",           "wujunshaabu",          0 },
    {  6, "碘伏消毒棉球",       "dianfuxiaodumianqiu",  0 },
    {  7, "医用手套",           "yiyongshoutao",        0 },
    {  8, "一次性口罩",         "yicixingkouzhao",      0 },
    {  9, "吸氧管",             "xiyangguaan",          0 },
    { 10, "引流袋",             "yinliudai",            0 },
    { 11, "尿袋",               "niaodai",              0 },
    { 12, "创口贴",             "chuangkoutie",         0 },
    { 13, "弹性绷带",           "tanxingbengdai",       0 },
    { 14, "医用棉签",           "yiyongmianqian",       0 },
    { 15, "压脉带",             "yamaidai",             0 },
    { 16, "真空采血管",         "zhenkongcaixueguaan",  0 },
    { 17, "采血针",             "caixuezhen",           0 },
    { 18, "导尿管",             "daoniaoguaan",         0 },
    { 19, "胃管",               "weiguaan",             0 },
    { 20, "吸痰管",             "xitanguaan",           0 },
    { 21, "雾化面罩",           "wuhuamianzhaao",       0 },
    { 22, "心电电极片",         "xindiandianjipian",    0 },
    { 23, "输血器",             "shuxueqi",             0 },
    { 24, "血糖试纸",           "xuetangshizhi",        0 },
    { 25, "体温计",             "tiwennji",             0 },
    { 26, "手术刀片",           "shoushudaopian",       0 },
    { 27, "手术缝合针",         "shoushufenghezhen",    0 },
    { 28, "可吸收缝合线",       "kexishoufenghexiaan",  0 },
    { 29, "止血海绵",           "zhixuehaimian",        0 },
    { 30, "一次性手术衣",       "yicixingshooshuyi",    0 },
    { 31, "一次性床单",         "yicixingchuangdan",    0 },
    { 32, "氧气湿化瓶",         "yangqishihuaaping",    0 },
    { 33, "头皮针",             "toupizhen",            0 },
    { 34, "三通接头",           "santoongjietou",       0 },
    { 35, "延长管",             "yanchangguaan",        0 },
    /* -- 管制耗材 (is_controlled=1) -- */
    { 36, "吗啡注射液",         "maafeizhusheeye",      1 },
    { 37, "芬太尼贴剂",         "fentainnitieji",       1 },
    { 38, "哌替啶注射液",       "paitidingzhusheeye",   1 },
    { 39, "瑞芬太尼",           "ruifentaini",          1 },
    { 40, "舒芬太尼",           "shufentaini",          1 },
    { 41, "氯胺酮注射液",       "lvantongzhusheeye",    1 },
    { 42, "右美沙芬",           "youmeishaafen",        1 },
    { 43, "地西泮注射液",       "dixipanzhusheeye",     1 },
    { 44, "咪达唑仑",           "midazuolun",           1 },
    { 45, "丙泊酚",             "bingbofeen",           1 },
    { 46, "曲马多注射液",       "qumaduozhusheeye",     1 },
    { 47, "麻黄碱注射液",       "mahuangjianzhusheeye", 1 },
    { 48, "氟马西尼",           "fvmaxini",             1 },
    { 49, "纳洛酮注射液",       "naluotongzhusheeye",   1 },
    { 50, "阿托品注射液",       "atuopinzhusheeye",     1 },
    { 51, "肾上腺素",           "shenshangxiansu",      1 },
    { 52, "去甲肾上腺素",       "qujiashenshangxiansu", 1 },
    { 53, "多巴胺注射液",       "duobaanzhusheeye",     1 },
    { 54, "利多卡因",           "liduokayin",           1 },
    { 55, "异丙酚",             "yibingfeen",           1 },
};
const size_t g_item_map_size = sizeof(g_item_map) / sizeof(g_item_map[0]);

const med_item_entry_t* med_item_lookup(uint16_t item_id)
{
    for (size_t i = 0; i < g_item_map_size; i++) {
        if (g_item_map[i].item_id == item_id) {
            return &g_item_map[i];
        }
    }
    return NULL;
}

const med_item_entry_t* med_item_search_by_name(const char *keyword)
{
    if (!keyword) return NULL;
    for (size_t i = 0; i < g_item_map_size; i++) {
        if (strstr(g_item_map[i].name, keyword) != NULL) {
            return &g_item_map[i];
        }
    }
    return NULL;
}

/* ==== StatusMap: SPD 标准提示语 ==== */
const EXT_RAM_ATTR char *g_status_map[] = {
    [MED_STATUS_AUTH_OK]              = "权限确认，请取药",
    [MED_STATUS_AUTH_FAIL]            = "警告，权限不足，严禁开启",
    [MED_STATUS_TIMEOUT]              = "操作超时，请重新唤醒",
    [MED_STATUS_OP_DONE]              = "操作结束",
    [MED_STATUS_PLEASE_SWIPE]         = "请刷权限卡",
    [MED_STATUS_QUERYING]             = "正在查询中，请稍后",
    [MED_STATUS_RFID_ANOMALY]         = "检测到物料异常，取出未授权，请核对标签",
    [MED_STATUS_WEIGHT_PREFIX]        = "当前重量为",
    [MED_STATUS_REMAIN_PREFIX]        = "当前余量为",
    [MED_STATUS_TEMP_PREFIX]          = "当前温度",
    [MED_STATUS_HUMID_PREFIX]         = "湿度",
    [MED_STATUS_ITEM_LOCATION_PREFIX] = "存放于",
    [MED_STATUS_ITEM_LOCATION_SUFFIX] = "号柜",
    [MED_STATUS_LIST_PREFIX]          = "清单如下",
    [MED_STATUS_LIST_CONJUNCTION]     = "以及",
    [MED_STATUS_LOW_STOCK]            = "余量不足，请及时补货",
    [MED_STATUS_REBOOTING]            = "正在重启",
    [MED_STATUS_WELCOME]              = "系统就绪",
    [MED_STATUS_GRAM]                 = "克",
    [MED_STATUS_KG]                   = "公斤",
};
const size_t g_status_map_size = sizeof(g_status_map) / sizeof(g_status_map[0]);

const char* med_status_get(med_status_id_t id)
{
    if ((int)id >= 0 && (size_t)id < g_status_map_size) {
        return g_status_map[id];
    }
    return "";
}
