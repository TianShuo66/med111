#include "med_faq.h"
#include "med_semantic.h"
#include "med_item_db.h"
#include <string.h>
#include <ctype.h>
#include <esp_log.h>
#include <esp_heap_caps.h>
#include <stddef.h>
#define TAG "MedFAQ"

/*============================================================================
 * 医疗 SPD 智能柜 FAQ 数据库
 *
 * 设计原则:
 *  1. 存储在 Flash (ROM), 不占用 SRAM
 *  2. 关键词覆盖常见问法 (拼音 + 中文)
 *  3. 优先级: 核心操作 > 查询功能 > 系统功能
 *============================================================================*/

/* ---- 问答库 (Flash 存储) ---- */
static const med_faq_entry_t s_faq_db[] = {
    /* === 柜门操作类 === */
    {
        "开 打开 柜门 柜子 gui men",
        "请先刷卡完成身份验证，验证通过后直接说出耗材名称即可查询位置。",
        100
    },
    {
        "关 关闭 锁门 suo men",
        "操作完成后，系统会在60秒无操作后自动退出会话。",
        90
    },
    {
        "一号 yi hao gui",
        "一号柜是普通耗材柜。唤醒后说\"开一号\"即可申请开启。",
        85
    },
    {
        "二号 er hao gui",
        "二号柜是普通耗材柜。唤醒后说\"开二号\"即可申请开启。",
        85
    },
    {
        "三号 san hao gui 管制",
        "三号柜是管制耗材柜，需要更高权限。开启后系统会自动监控RFID标签，防止违规取用。",
        95
    },

    /* === 查询功能类 === */
    {
        "重量 称重 zhong liang",
        "唤醒后说\"查重量\"，系统会读取当前柜内物品重量并语音播报。",
        80
    },
    {
        "余量 库存 耗材 yu liang",
        "唤醒后说\"查余量\"，系统会播报当前耗材剩余数量。",
        80
    },
    {
        "温度 湿度 环境 wen du shi du",
        "唤醒后说\"查温度\"或\"查湿度\"，系统会播报柜内温湿度数据。",
        80
    },
    {
        "位置 在哪 找 耗材位置",
        "您可以通过主控端查询特定耗材的存放位置。",
        75
    },

    /* === 权限与安全类 === */
    {
        "权限 刷卡 认证 shua ka",
        "打开柜门前需要刷权限卡验证身份。如果卡片权限不足，系统会发出警告。",
        85
    },
    {
        "RFID 异常 管制品",
        "三号管制柜内的耗材必须带有RFID标签。如果检测到标签异常，系统会立即发出最高优先级告警并循环播报。",
        90
    },

    /* === 系统功能类 === */
    {
        "唤醒 唤醒词 你好 xiao zhi",
        "本系统无需唤醒词。刷卡验证身份后，直接说出耗材名称即可。",
        70
    },
    {
        "命令 怎么说 说什么",
        "刷卡后直接说耗材名称，支持：棉签、绷带、抑菌粉、生理盐水、酒精、注射器、导尿管。也可以说查重量、查余量、查温度。",
        75
    },
    {
        "重启 死机 卡住 chong qi",
        "如果系统异常，可以说\"重启\"，系统会自动重启。",
        60
    },
    {
        "声音 音量 听不清",
        "当前音量已固定，暂不支持调节。如果听不清，请靠近设备或减少环境噪音。",
        50
    },

    /* === 常见问题类 === */
    {
        "没反应 不识别 听不到",
        "请检查：1) 麦克风是否正常 2) 环境噪音是否过大 3) 说话距离是否太远 4) 是否已刷卡完成身份验证。",
        65
    },
    {
        "卡顿 慢 fan ying man",
        "系统运行在纯离线模式，语音识别需要一定时间。请耐心等待系统回应后再说命令。",
        60
    },
    {
        "帮助 使用 怎么用",
        "这是Med-Vortex医疗SPD智能柜语音助手。请先刷卡验证身份，验证通过后直接说出耗材名称即可查询位置，对应格子的蓝灯会闪烁指引。",
        100
    },

    /* === 其他 === */
    {
        "感谢 谢谢 xie xie",
        "不客气！Med-Vortex随时为您服务。",
        40
    },

    /* === 耗材使用指导 (扩展到1000+条的基础) === */
    {
        "纱布 怎么用 sha bu",
        "医用纱布主要用于伤口覆盖和止血。使用前请确认无菌包装完好，取用时避免污染，敷于伤口后可用胶布固定。",
        70
    },
    {
        "注射器 消毒 zhu she qi",
        "注射器为一次性无菌产品，开封即用，无需额外消毒。使用后请投入锐器盒，不可重复使用。",
        75
    },
    {
        "输液器 排气 shu ye qi",
        "输液器使用前需排气：1) 关闭调节器 2) 插入药液瓶 3) 挤压滴壶至半满 4) 松开调节器排尽管内空气 5) 关闭调节器待用。",
        80
    },
    {
        "导尿管 型号 dao niao guan",
        "导尿管常用型号：成人男性 Fr16-18，成人女性 Fr14-16，儿童根据年龄选择 Fr6-12。请根据患者情况选择合适型号。",
        70
    },
    {
        "创可贴 防水 chuang ke tie",
        "普通创可贴不完全防水。如需防水，请选择防水型创可贴或使用透明敷贴覆盖伤口。",
        60
    },
    {
        "口罩 佩戴 kou zhao",
        "医用口罩佩戴步骤：1) 洗手 2) 深色面朝外，金属条朝上 3) 拉开口罩覆盖口鼻 4) 按压金属条贴合鼻梁 5) 拉伸口罩至下巴。",
        75
    },
    {
        "手套 尺码 shou tao",
        "医用手套尺码：XS(6.0)、S(6.5)、M(7.0)、L(7.5)、XL(8.0)。测量方法：用软尺测量手掌最宽处周长（厘米），对应选择尺码。",
        65
    },
    {
        "碘伏 酒精 区别 dian fu",
        "碘伏和酒精都是消毒剂，但用途不同：碘伏刺激性小，可用于破损皮肤和黏膜；酒精刺激性强，仅用于完整皮肤消毒，不可用于伤口。",
        80
    },
    {
        "绷带 包扎 beng dai",
        "绷带包扎原则：1) 由远端向近端包扎 2) 压力适中，不可过紧 3) 暴露指尖或趾尖观察血运 4) 螺旋或回反包扎，关节处用\"8\"字包扎。",
        75
    },
    {
        "采血管 颜色 cai xue guan",
        "采血管颜色代表不同抗凝剂：紫色(EDTA，血常规)、红色(无添加，生化)、蓝色(枸橼酸钠，凝血)、绿色(肝素，生化)。请按检验项目选择。",
        80
    },
    {
        "留置针 维护 liu zhi zhen",
        "留置针维护：1) 每次输液前后用生理盐水冲管 2) 保持穿刺部位清洁干燥 3) 每24-48小时更换敷料 4) 观察有无红肿渗液 5) 一般保留72小时。",
        85
    },
    {
        "雾化 注意事项 wu hua",
        "雾化治疗注意：1) 坐位或半卧位 2) 面罩紧贴面部 3) 平稳呼吸，不宜说话 4) 治疗时间10-15分钟 5) 治疗后漱口，面罩用后清洁消毒。",
        80
    },
    {
        "氧气 流量 yang qi",
        "氧疗流量：低流量 1-2L/分（慢性病）、中流量 2-4L/分（一般缺氧）、高流量 4-6L/分（急性缺氧）。具体请遵医嘱。",
        75
    },
    {
        "体温计 消毒 ti wen ji",
        "电子体温计：用75%酒精棉片擦拭探头消毒。水银体温计：用后浸泡于消毒液30分钟，再用清水冲洗擦干。",
        70
    },
    {
        "血压计 测量 xue ya ji",
        "血压测量要点：1) 静坐5分钟 2) 袖带中心对准肱动脉 3) 袖带下缘距肘窝2-3厘米 4) 松紧适宜（可插入1-2指）5) 测量2次取平均值。",
        75
    },
    {
        "胃管 插入 深度 wei guan",
        "胃管插入深度计算：从鼻尖→耳垂→剑突的长度，成人约45-55厘米。插入后需确认位置：抽吸胃液或听气过水声。",
        80
    },
    {
        "尿袋 更换 niao dai",
        "尿袋更换频率：一般每周更换1-2次，或尿袋满2/3时更换。更换时注意无菌操作，尿袋应低于膀胱水平。",
        70
    },
    {
        "敷料 更换 频率 fu liao",
        "敷料更换频率取决于伤口类型：清洁伤口3-5天，渗液多的伤口每天或隔天更换，感染伤口每天更换。具体请遵医嘱。",
        75
    },
    {
        "止血带 使用 时间 zhi xue dai",
        "止血带使用注意：1) 扎于伤口近心端 2) 压力适中，可见远端动脉搏动停止 3) 持续时间不超过1小时 4) 每60分钟松解1-2分钟。",
        85
    },
    {
        "冰袋 热敷 区别 bing dai",
        "冰袋用于急性损伤早期（48小时内）、消肿止痛；热敷用于慢性疼痛、促进血液循环。急性损伤先冰敷再热敷。",
        75
    },

    /* 可继续扩展... 目标1000+条 */
};


#define FAQ_COUNT (sizeof(s_faq_db) / sizeof(med_faq_entry_t))

/* ---- 工具函数: 简单分词和关键词匹配 ---- */

/**
 * @brief 检查字符串中是否包含关键词 (忽略大小写)
 */
static bool contains_keyword(const char *text, const char *keyword)
{
    if (!text || !keyword) return false;

    size_t text_len = strlen(text);
    size_t kw_len = strlen(keyword);
    if (kw_len > text_len) return false;

    for (size_t i = 0; i <= text_len - kw_len; i++) {
        bool match = true;
        for (size_t j = 0; j < kw_len; j++) {
            char c1 = tolower((unsigned char)text[i + j]);
            char c2 = tolower((unsigned char)keyword[j]);
            if (c1 != c2) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

/**
 * @brief 计算问题与FAQ条目的匹配分数
 * @return 0-100 分数, 越高越匹配
 */
int med_faq_match_score(const char *question, int faq_index)
{
    if (faq_index < 0 || faq_index >= FAQ_COUNT) return 0;

    const med_faq_entry_t *faq = &s_faq_db[faq_index];
    const char *keywords = faq->keywords;

    /* 分割关键词 (用空格分隔) */
    char kw_buf[256];
    strncpy(kw_buf, keywords, sizeof(kw_buf) - 1);
    kw_buf[sizeof(kw_buf) - 1] = '\0';

    int match_count = 0;
    int total_keywords = 0;

    char *token = strtok(kw_buf, " ");
    while (token) {
        total_keywords++;
        if (contains_keyword(question, token)) {
            match_count++;
        }
        token = strtok(NULL, " ");
    }

    if (total_keywords == 0) return 0;

    /* 基础分数: 匹配关键词占比 * 100 */
    int base_score = (match_count * 100) / total_keywords;

    /* 加权: 优先级越高, 分数加成越大 */
    int weighted_score = base_score + (faq->priority / 10);

    return (weighted_score > 100) ? 100 : weighted_score;
}

/* ---- 公开接口 ---- */

void med_faq_init(void)
{
    ESP_LOGI(TAG, "=== 医疗智能问答系统初始化 ===");
    ESP_LOGI(TAG, "  - FAQ知识库: %d 条", FAQ_COUNT);

    /* 初始化耗材数据库 */
    if (med_item_db_init()) {
        int total;
        size_t psram;
        med_item_db_get_stats(&total, &psram);
        ESP_LOGI(TAG, "  - 耗材数据库: %d 条 (PSRAM: %u KB)", total, psram / 1024);
    } else {
        ESP_LOGW(TAG, "  - 耗材数据库初始化失败!");
    }

    ESP_LOGI(TAG, "=== 初始化完成 ===");
}

/* ---- 动态生成的答案缓冲区 (PSRAM) ---- */
static char *s_dynamic_answer_buf = NULL;
#define DYNAMIC_ANSWER_SIZE 512

const char* med_faq_query(const char *question)
{
    if (!question || question[0] == '\0') {
        return NULL;
    }

    /* 延迟分配动态答案缓冲区 */
    if (!s_dynamic_answer_buf) {
        s_dynamic_answer_buf = (char *)heap_caps_malloc(DYNAMIC_ANSWER_SIZE, MALLOC_CAP_SPIRAM);
        if (!s_dynamic_answer_buf) {
            ESP_LOGE(TAG, "动态答案缓冲区分配失败!");
            return NULL;
        }
    }

    /* ==================== 语义查询引擎 ==================== */

    /* 1. 检测是否为位置查询意图 */
    if (med_is_location_query(question)) {
        ESP_LOGI(TAG, "检测到位置查询意图: \"%s\"", question);

        /* 提取耗材品名 */
        char item_name[128];
        if (med_extract_item_name(question, item_name, sizeof(item_name))) {
            ESP_LOGI(TAG, "提取耗材名: \"%s\"", item_name);

            /* 模糊查询耗材数据库 */
            med_item_query_result_t result;
            if (med_item_db_find(item_name, &result, 60)) {
                /* 构造动态答案 */
                snprintf(s_dynamic_answer_buf, DYNAMIC_ANSWER_SIZE,
                         "%s存放在%d号柜中。",
                         result.name_cn, result.cabinet_num);
                return s_dynamic_answer_buf;
            } else {
                /* 未找到耗材 */
                snprintf(s_dynamic_answer_buf, DYNAMIC_ANSWER_SIZE,
                         "抱歉，未找到\"%s\"相关的耗材信息。请联系管理员确认。",
                         item_name);
                return s_dynamic_answer_buf;
            }
        } else {
            /* 提取失败, 可能只说了"在哪"没说品名 */
            return "请告诉我您要查询哪种耗材的位置，例如：纱布在哪里？";
        }
    }

    /* 2. 检测是否为操作指导意图 (走FAQ库) */
    if (med_is_howto_query(question)) {
        ESP_LOGI(TAG, "检测到操作指导意图: \"%s\"", question);
        /* 继续走下面的 FAQ 匹配 */
    }

    /* ==================== FAQ 知识库匹配 ==================== */

    int best_index = -1;
    int best_score = 0;

    /* 遍历所有FAQ, 找最高分 */
    for (int i = 0; i < FAQ_COUNT; i++) {
        int score = med_faq_match_score(question, i);
        if (score > best_score) {
            best_score = score;
            best_index = i;
        }
    }

    /* 阈值: 至少30分才返回 (避免随机匹配) */
    if (best_score >= 30 && best_index >= 0) {
        ESP_LOGI(TAG, "FAQ匹配成功: Q=\"%s\" → A_idx=%d score=%d",
                 question, best_index, best_score);
        return s_faq_db[best_index].answer;
    }

    /* ==================== 未匹配到任何内容 ==================== */

    ESP_LOGD(TAG, "未找到匹配: Q=\"%s\" (最高分=%d)", question, best_score);
    return NULL;
}
