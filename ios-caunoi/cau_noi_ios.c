// Cau noi chiaki-ng cho ung dung iPhone "Dich Phu De Game" - AGPL-3.0
#include "cau_noi_ios.h"

#include <chiaki/config.h>
#include <chiaki/common.h>
#include <chiaki/log.h>
#include <chiaki/regist.h>
#include <chiaki/session.h>
#include <chiaki/discovery.h>
#include <chiaki/controller.h>
#include <chiaki/remote/holepunch.h>
#if CHIAKI_LIB_ENABLE_OPUS
#include <chiaki/opusdecoder.h>
#endif

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <unistd.h>
#include <signal.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <time.h>

static ChiakiLog g_log;
static cn_ham_nhat_ky g_nhat_ky;
static void *g_nhat_ky_user;
static bool g_da_khoi_dong;

static void log_cb(ChiakiLogLevel level, const char *msg, void *user)
{
	(void)user;
	if(g_nhat_ky)
		g_nhat_ky((int)level, msg, g_nhat_ky_user);
}

int cn_khoi_dong(cn_ham_nhat_ky nhat_ky, void *user)
{
	g_nhat_ky = nhat_ky;
	g_nhat_ky_user = user;
	chiaki_log_init(&g_log, CHIAKI_LOG_ALL & ~CHIAKI_LOG_VERBOSE, log_cb, NULL);
	// 27/10: iPhone mac dinh GIET ung dung khi ghi vao ket noi PS5 da dong (SIGPIPE) -> bo qua,
	// de loi tra ve binh thuong (PS5 tu choi ghep doi / ngat phien thi khong van ung dung)
	signal(SIGPIPE, SIG_IGN);
	if(g_da_khoi_dong)
		return 0;
	ChiakiErrorCode err = chiaki_lib_init();
	if(err != CHIAKI_ERR_SUCCESS)
	{
		CHIAKI_LOGE(&g_log, "chiaki_lib_init loi: %s", chiaki_error_string(err));
		return 1;
	}
	g_da_khoi_dong = true;
	return 0;
}

static int hex_sang_byte(const char *hex, uint8_t *out, size_t out_size)
{
	if(!hex || strlen(hex) != out_size * 2)
		return 1;
	for(size_t i = 0; i < out_size; i++)
	{
		unsigned v;
		if(sscanf(hex + i * 2, "%2x", &v) != 1)
			return 1;
		out[i] = (uint8_t)v;
	}
	return 0;
}

static void byte_sang_hex(const uint8_t *b, size_t n, char *out)
{
	for(size_t i = 0; i < n; i++)
		sprintf(out + i * 2, "%02x", b[i]);
	out[n * 2] = 0;
}

// ---------------------------------------------------------------- ghep doi

typedef struct
{
	ChiakiMutex mutex;
	ChiakiCond cond;
	bool xong;
	ChiakiRegistEventType kieu;
	ChiakiRegisteredHost may;
} DangKy;

static void dang_ky_cb(ChiakiRegistEvent *ev, void *user)
{
	DangKy *dk = user;
	chiaki_mutex_lock(&dk->mutex);
	dk->kieu = ev->type;
	if(ev->type == CHIAKI_REGIST_EVENT_TYPE_FINISHED_SUCCESS && ev->registered_host)
		dk->may = *ev->registered_host;
	dk->xong = true;
	chiaki_mutex_unlock(&dk->mutex);
	chiaki_cond_signal(&dk->cond);
}

int cn_ghep_doi(const char *ip, const uint8_t tai_khoan[8], uint32_t ma_pin, bool ps4, cn_ket_qua_ghep *kq)
{
	memset(kq, 0, sizeof(*kq));
	ChiakiRegistInfo info;
	memset(&info, 0, sizeof(info));
	info.target = ps4 ? CHIAKI_TARGET_PS4_10 : CHIAKI_TARGET_PS5_1;
	info.host = ip;
	info.broadcast = false;
	info.psn_online_id = NULL;
	memcpy(info.psn_account_id, tai_khoan, CHIAKI_PSN_ACCOUNT_ID_SIZE);
	info.pin = ma_pin;
	info.console_pin = 0;
	info.holepunch_info = NULL;
	info.rudp = NULL;

	DangKy dk;
	memset(&dk, 0, sizeof(dk));
	chiaki_mutex_init(&dk.mutex, false);
	chiaki_cond_init(&dk.cond);
	ChiakiRegist regist;
	if(chiaki_regist_start(&regist, &g_log, &info, dang_ky_cb, &dk) != CHIAKI_ERR_SUCCESS)
	{
		snprintf(kq->loi, sizeof(kq->loi), "Không bắt đầu ghép đôi được");
		chiaki_cond_fini(&dk.cond);
		chiaki_mutex_fini(&dk.mutex);
		return 2;
	}
	chiaki_mutex_lock(&dk.mutex);
	for(int i = 0; i < 300 && !dk.xong; i++)   // toi da ~30 giay
		chiaki_cond_timedwait(&dk.cond, &dk.mutex, 100);
	bool xong = dk.xong;
	chiaki_mutex_unlock(&dk.mutex);
	if(!xong)
		chiaki_regist_stop(&regist);
	chiaki_regist_fini(&regist);
	chiaki_cond_fini(&dk.cond);
	chiaki_mutex_fini(&dk.mutex);

	if(xong && dk.kieu == CHIAKI_REGIST_EVENT_TYPE_FINISHED_SUCCESS)
	{
		kq->ok = true;
		byte_sang_hex((const uint8_t *)dk.may.rp_regist_key, sizeof(dk.may.rp_regist_key), kq->regist_key);
		byte_sang_hex(dk.may.rp_key, sizeof(dk.may.rp_key), kq->morning);
		dk.may.server_nickname[sizeof(dk.may.server_nickname) - 1] = 0;
		snprintf(kq->ten_may, sizeof(kq->ten_may), "%s", dk.may.server_nickname);
		return 0;
	}
	snprintf(kq->loi, sizeof(kq->loi), "%s", !xong ? "Hết giờ - PS5 không trả lời" :
		(dk.kieu == CHIAKI_REGIST_EVENT_TYPE_FINISHED_CANCELED ? "Đã huỷ" : "Ghép đôi không thành - kiểm tra IP, mã 8 số còn hạn và đúng tài khoản PSN đang bật Chơi từ xa"));
	return 3;
}

// ---------------------------------------------------------------- phien choi tu xa

typedef struct
{
	ChiakiSession session;
	ChiakiConnectInfo ci;
	char ip[64];
	cn_ham_hinh hinh;
	cn_ham_su_kien su_kien;
	void *user;
	// 1.1.10: choi tu xa qua PSN - am thanh game + tay cam
	bool tu_xa;
	cn_ham_am_thanh am_thanh;
	ChiakiControllerState tay_cam;
#if CHIAKI_LIB_ENABLE_OPUS
	ChiakiOpusDecoder opus;
	bool co_opus;
#endif
	uint32_t kenh, tan_so;
} Phien;

static bool hinh_cb(uint8_t *buf, size_t buf_size, int32_t frames_lost, bool frame_recovered, void *user)
{
	(void)frame_recovered;
	Phien *p = user;
	if(p->hinh)
		p->hinh(buf, buf_size, frames_lost, p->user);
	return true;
}

static void su_kien_cb(ChiakiEvent *event, void *user)
{
	Phien *p = user;
	if(!p->su_kien)
		return;
	char ly_do[200];
	switch(event->type)
	{
		case CHIAKI_EVENT_CONNECTED:
			p->su_kien(CN_SK_DA_KET_NOI, "", p->user);
			break;
		case CHIAKI_EVENT_LOGIN_PIN_REQUEST:
			p->su_kien(CN_SK_CAN_PIN, "", p->user);
			break;
		case CHIAKI_EVENT_QUIT:
			snprintf(ly_do, sizeof(ly_do), "%s%s%s",
					chiaki_quit_reason_string(event->quit.reason),
					event->quit.reason_str ? " - " : "",
					event->quit.reason_str ? event->quit.reason_str : "");
			p->su_kien(CN_SK_KET_THUC, ly_do, p->user);
			break;
		case CHIAKI_EVENT_RUMBLE:
			// 1.1.10: PS5 rung tay cam -> "trai,phai" (0..255)
			snprintf(ly_do, sizeof(ly_do), "%u,%u", (unsigned)event->rumble.left, (unsigned)event->rumble.right);
			p->su_kien(CN_SK_RUNG, ly_do, p->user);
			break;
		default:
			break;
	}
}

static void khong_hien_cb(void *user, bool khong_hien)
{
	Phien *p = user;
	if(p->su_kien)
		p->su_kien(khong_hien ? CN_SK_BI_CHAN_HINH : CN_SK_HET_CHAN_HINH, "", p->user);
}

static void am_gan(Phien *p);

// phien choi O NHA. am_thanh = NULL -> khong xin tieng (nhu truoc)
static void *ket_noi_nha(const char *ip, const char *regist_key_hex, const char *morning_hex, bool ps4, int fps,
		cn_ham_hinh hinh, cn_ham_am_thanh am_thanh, cn_ham_su_kien su_kien, void *user, char *loi, size_t loi_size)
{
	Phien *p = calloc(1, sizeof(Phien));
	if(!p)
		return NULL;
	snprintf(p->ip, sizeof(p->ip), "%s", ip);
	p->hinh = hinh;
	p->su_kien = su_kien;
	p->am_thanh = am_thanh;
	p->user = user;

	ChiakiConnectInfo *ci = &p->ci;
	ci->ps5 = !ps4;
	ci->host = p->ip;
	if(hex_sang_byte(regist_key_hex, (uint8_t *)ci->regist_key, sizeof(ci->regist_key)) != 0
		|| hex_sang_byte(morning_hex, ci->morning, sizeof(ci->morning)) != 0)
	{
		snprintf(loi, loi_size, "Thông tin ghép đôi bị hỏng - ghép đôi lại");
		free(p);
		return NULL;
	}
	chiaki_connect_video_profile_preset(&ci->video_profile, CHIAKI_VIDEO_RESOLUTION_PRESET_1080p,
		fps >= 60 ? CHIAKI_VIDEO_FPS_PRESET_60 : CHIAKI_VIDEO_FPS_PRESET_30);
	if(fps >= 60)
		ci->video_profile.bitrate = 20000;	/* 30 Mbps -> 20 Mbps: it goi dot bien hon tren Wi-Fi iPhone, van du net de doc chu */
	ci->video_profile.codec = CHIAKI_CODEC_H264;
	ci->video_profile_auto_downgrade = true;
	ci->enable_keyboard = false;
	ci->enable_dualsense = false;
#if CHIAKI_LIB_ENABLE_OPUS
	ci->audio_video_disabled = am_thanh ? CHIAKI_NONE_DISABLED : CHIAKI_AUDIO_DISABLED;
#else
	ci->audio_video_disabled = CHIAKI_AUDIO_DISABLED;
#endif
	ci->auto_regist = false;
	ci->holepunch_session = NULL;
	ci->packet_loss_max = 0.05;
	ci->enable_idr_on_fec_failure = true;

	ChiakiErrorCode err = chiaki_session_init(&p->session, ci, &g_log);
	if(err != CHIAKI_ERR_SUCCESS)
	{
		snprintf(loi, loi_size, "Không khởi tạo được phiên: %s", chiaki_error_string(err));
		free(p);
		return NULL;
	}
	ChiakiCtrlDisplaySink sink;
	memset(&sink, 0, sizeof(sink));
	sink.user = p;
	sink.cantdisplay_cb = khong_hien_cb;
	chiaki_session_ctrl_set_display_sink(&p->session, &sink);
	chiaki_session_set_event_cb(&p->session, su_kien_cb, p);
	chiaki_session_set_video_sample_cb(&p->session, hinh_cb, p);
	am_gan(p);

	err = chiaki_session_start(&p->session);
	if(err != CHIAKI_ERR_SUCCESS)
	{
		snprintf(loi, loi_size, "Không kết nối được: %s", chiaki_error_string(err));
		chiaki_session_fini(&p->session);
#if CHIAKI_LIB_ENABLE_OPUS
		if(p->co_opus)
			chiaki_opus_decoder_fini(&p->opus);
#endif
		free(p);
		return NULL;
	}
	return p;
}

void *cn_ket_noi(const char *ip, const char *regist_key_hex, const char *morning_hex, bool ps4, int fps,
		cn_ham_hinh hinh, cn_ham_su_kien su_kien, void *user, char *loi, size_t loi_size)
{
	return ket_noi_nha(ip, regist_key_hex, morning_hex, ps4, fps, hinh, NULL, su_kien, user, loi, loi_size);
}

void *cn_ket_noi_tieng(const char *ip, const char *regist_key_hex, const char *morning_hex, bool ps4, int fps,
		cn_ham_hinh hinh, cn_ham_am_thanh am_thanh, cn_ham_su_kien su_kien, void *user, char *loi, size_t loi_size)
{
	return ket_noi_nha(ip, regist_key_hex, morning_hex, ps4, fps, hinh, am_thanh, su_kien, user, loi, loi_size);
}

void cn_ngat(void *phien)
{
	Phien *p = phien;
	if(!p)
		return;
	chiaki_session_stop(&p->session);
	chiaki_session_join(&p->session);
	chiaki_session_fini(&p->session);
#if CHIAKI_LIB_ENABLE_OPUS
	if(p->co_opus)
		chiaki_opus_decoder_fini(&p->opus);
#endif
	free(p);
}

// 23/12: cho PS5 vao che do nghi. CHI goi khi phien DA NOI, truoc cn_ngat. 0 = da xep lenh gui.
int cn_cho_nghi(void *phien)
{
	Phien *p = phien;
	if(!p)
		return -1;
	return chiaki_session_goto_bed(&p->session) == CHIAKI_ERR_SUCCESS ? 0 : -1;
}

// ---------------------------------------------------------------- tim PS5 (hoi tung dia chi)

typedef struct
{
	cn_ham_thay_may thay;
	void *user;
} TimCtx;

static void tim_cb(ChiakiDiscoveryHost *host, void *user)
{
	TimCtx *t = user;
	if(!t->thay || !host->host_addr)
		return;
	t->thay(host->host_addr, host->host_name ? host->host_name : "",
		host->host_type ? host->host_type : "",
		chiaki_discovery_host_state_string(host->state), t->user);
}

static bool la_mang_noi_bo(uint32_t ip)   // ip theo thu tu may (host order)
{
	return (ip >> 24) == 10 || (ip >> 20) == (172 << 4 | 1) || (ip >> 16) == (192 << 8 | 168);
}

int cn_tim_ps5(int mili_giay, cn_ham_thay_may thay, void *user)
{
	// cac mang /24 cua may (Wi-Fi, day mang...) - toi da 4 mang
	uint32_t mang[4];
	uint32_t cua_minh[4];
	int so_mang = 0;
	struct ifaddrs *ds = NULL;
	if(getifaddrs(&ds) == 0)
	{
		for(struct ifaddrs *i = ds; i && so_mang < 4; i = i->ifa_next)
		{
			if(!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !(i->ifa_flags & IFF_UP) || (i->ifa_flags & IFF_LOOPBACK))
				continue;
			uint32_t ip = ntohl(((struct sockaddr_in *)i->ifa_addr)->sin_addr.s_addr);
			if(!la_mang_noi_bo(ip))
				continue;
			uint32_t m = ip & 0xFFFFFF00u;
			bool trung = false;
			for(int k = 0; k < so_mang; k++)
				if(mang[k] == m)
					trung = true;
			if(trung)
				continue;
			char s[INET_ADDRSTRLEN];
			inet_ntop(AF_INET, &((struct sockaddr_in *)i->ifa_addr)->sin_addr, s, sizeof(s));
			CHIAKI_LOGI(&g_log, "Tim PS5 trong mang %s (%s)", s, i->ifa_name);
			cua_minh[so_mang] = ip;
			mang[so_mang++] = m;
		}
		freeifaddrs(ds);
	}
	if(so_mang == 0)
	{
		CHIAKI_LOGE(&g_log, "Khong thay mang Wi-Fi noi bo");
		return 1;
	}

	// nhat ky rieng IM LANG: hoi 254 dia chi, dia chi trong bao loi tung cai -> chi dem, bao 1 dong
	static ChiakiLog log_im;
	chiaki_log_init(&log_im, 0, NULL, NULL);
	ChiakiDiscovery discovery;
	if(chiaki_discovery_init(&discovery, &log_im, AF_INET) != CHIAKI_ERR_SUCCESS)
		return 2;
	int so_loi = 0;
	TimCtx ctx = { thay, user };
	ChiakiDiscoveryThread thread;
	if(chiaki_discovery_thread_start(&thread, &discovery, tim_cb, &ctx) != CHIAKI_ERR_SUCCESS)
	{
		chiaki_discovery_fini(&discovery);
		return 2;
	}

	ChiakiDiscoveryPacket packet;
	memset(&packet, 0, sizeof(packet));
	packet.cmd = CHIAKI_DISCOVERY_CMD_SRCH;
	packet.protocol_version = CHIAKI_DISCOVERY_PROTOCOL_VERSION_PS5;
	struct sockaddr_in addr;
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = htons(CHIAKI_DISCOVERY_PORT_PS5);

	int so_vong = mili_giay >= 1500 ? 2 : 1;      // hoi 2 vong cho chac (goi UDP co the rot)
	for(int vong = 0; vong < so_vong; vong++)
	{
		for(int k = 0; k < so_mang; k++)
			for(uint32_t d = 1; d < 255; d++)
			{
				uint32_t ip = mang[k] | d;
				if(ip == cua_minh[k])
					continue;
				addr.sin_addr.s_addr = htonl(ip);
				if(chiaki_discovery_send(&discovery, &packet, (struct sockaddr *)&addr, sizeof(addr)) != CHIAKI_ERR_SUCCESS)
					so_loi++;
				if((d & 31) == 0)
					usleep(2000);     // gian ra chut cho bo dinh tuyen khong rot goi
			}
		usleep((useconds_t)(mili_giay / so_vong) * 1000);
	}

	chiaki_discovery_thread_stop(&thread);
	chiaki_discovery_fini(&discovery);
	if(so_loi)
		CHIAKI_LOGI(&g_log, "Tim PS5: %d dia chi khong gui duoc (binh thuong voi dia chi trong)", so_loi);
	return 0;
}

// ================================================================ 1.1.10: CHOI TU XA KHAC MANG (PSN)
// Theo dung luong cua chiaki-ng GUI (gui/src/streamsession.cpp + qmlbackend.cpp):
// holepunch_session_init -> upnp_discover -> session_create -> create_offer -> session_start(duid) -> punch_hole(CTRL)
// -> chiaki_session_init (holepunch_session + psn_account_id) -> start. Thu vien tu dang ky + tu duc lo DATA.

void cn_nhat_ky_chi_tiet(bool bat)
{
	g_log.level_mask = bat ? CHIAKI_LOG_ALL : (CHIAKI_LOG_ALL & ~CHIAKI_LOG_VERBOSE);
}

static bool g_bo_upnp = false;
void cn_bo_upnp(bool bo)
{
	g_bo_upnp = bo;
}

void cn_dat_ca(const char *duong_dan)
{
	chiaki_holepunch_set_ca_file(duong_dan);
}

int cn_ds_ps5_psn(const char *token, cn_ham_ps5_psn thay, void *user, char *loi, size_t loi_size)
{
	ChiakiHolepunchDeviceInfo *ds = NULL;
	size_t n = 0;
	ChiakiErrorCode err = chiaki_holepunch_list_devices(token, CHIAKI_HOLEPUNCH_CONSOLE_TYPE_PS5, &ds, &n, &g_log);
	if(err != CHIAKI_ERR_SUCCESS)
	{
		snprintf(loi, loi_size, "%s", chiaki_error_string(err));
		return err == CHIAKI_ERR_HTTP_NONOK ? 2 : 1;
	}
	for(size_t i = 0; i < n; i++)
	{
		char hex[65];
		byte_sang_hex(ds[i].device_uid, sizeof(ds[i].device_uid), hex);
		char ten[33];
		memcpy(ten, ds[i].device_name, 32);
		ten[32] = 0;
		if(thay)
			thay(hex, ten, ds[i].remoteplay_enabled, user);
	}
	if(ds)
		chiaki_holepunch_free_device_list(&ds);
	return 0;
}

#if CHIAKI_LIB_ENABLE_OPUS
static void am_cai_dat_cb(uint32_t channels, uint32_t rate, void *user)
{
	Phien *p = user;
	p->kenh = channels;
	p->tan_so = rate;
}

static void am_khung_cb(int16_t *buf, size_t samples_count, void *user)
{
	Phien *p = user;
	if(p->am_thanh && p->kenh > 0)
		p->am_thanh(buf, samples_count, (int)p->kenh, (int)p->tan_so, p->user);
}
#endif

static void am_gan(Phien *p)
{
#if CHIAKI_LIB_ENABLE_OPUS
	if(!p->am_thanh)
		return;
	chiaki_opus_decoder_init(&p->opus, &g_log);
	p->co_opus = true;
	chiaki_opus_decoder_set_cb(&p->opus, am_cai_dat_cb, am_khung_cb, p);
	ChiakiAudioSink as;
	chiaki_opus_decoder_get_sink(&p->opus, &as);
	chiaki_session_set_audio_sink(&p->session, &as);
#else
	(void)p;
#endif
}


// ---- 1.1.11: CHUAN BI SAN phien PSN (mo ket noi Sony + tao phien + hoi STUN) luc mo man choi tu xa.
// Bam "Bat PS5" la vao thang buoc goi PS5. Phien chuan bi chi dung trong 20 giay (anh xa cong NAT co the het han),
// cu hon thi bo, lam moi. Dung phien chuan bi ma goi PS5 / duc lo loi -> tu lam lai 1 lan tu dau.
#define CN_HAN_CHUAN_BI_MS 20000
static pthread_mutex_t g_cb_khoa = PTHREAD_MUTEX_INITIALIZER;
static ChiakiHolepunchSession g_cb_hp = NULL;
static char g_cb_token[1024];
static uint64_t g_cb_luc = 0;
static bool g_cb_dang = false;
static bool g_cb_huy = false;      // roi man luc dang chuan bi -> chuan bi xong thi bo luon

static uint64_t cn_bay_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
}

// tao phien PSN toi buoc "tao offer" (chua goi PS5). Tra ve NULL neu loi; *buoc_loi = buoc dang lam khi loi
static ChiakiHolepunchSession cn_tao_phien_psn(const char *token, int *buoc_loi, ChiakiErrorCode *loi_cuoi)
{
	*loi_cuoi = CHIAKI_ERR_SUCCESS;
	*buoc_loi = CN_LOI_KHAC;
	ChiakiHolepunchSession hp = chiaki_holepunch_session_init(token, &g_log);
	if(!hp)
	{
		*loi_cuoi = CHIAKI_ERR_UNKNOWN;
		return NULL;
	}
	// 1.1.11: choi tu xa khong dung UPnP (Wi-Fi dang dung thuong khong phai mang nha PS5) -> bo luon (~3 giay)
	*buoc_loi = CN_LOI_PSN_HET_HAN;
	ChiakiErrorCode err = chiaki_holepunch_session_create(hp);
	if(err == CHIAKI_ERR_SUCCESS)
	{
		*buoc_loi = CN_LOI_KHAC;
		err = holepunch_session_create_offer(hp);
	}
	if(err != CHIAKI_ERR_SUCCESS)
	{
		*loi_cuoi = err;
		chiaki_holepunch_session_fini(hp);
		return NULL;
	}
	return hp;
}

void cn_chuan_bi_psn(const char *token)
{
	if(!token || strlen(token) >= sizeof(g_cb_token))
		return;
	pthread_mutex_lock(&g_cb_khoa);
	if(g_cb_dang || (g_cb_hp && strcmp(g_cb_token, token) == 0 && cn_bay_ms() - g_cb_luc < CN_HAN_CHUAN_BI_MS - 5000))
	{
		pthread_mutex_unlock(&g_cb_khoa);
		return;
	}
	ChiakiHolepunchSession cu = g_cb_hp;
	g_cb_hp = NULL;
	g_cb_dang = true;
	g_cb_huy = false;
	pthread_mutex_unlock(&g_cb_khoa);
	if(cu)
		chiaki_holepunch_session_fini(cu);

	CHIAKI_LOGI(&g_log, "TU XA: chuan bi san phien PSN...");
	uint64_t t0 = cn_bay_ms();
	int buoc = 0;
	ChiakiErrorCode err = CHIAKI_ERR_SUCCESS;
	chiaki_holepunch_ws_tra_loi(NULL, NULL);
	ChiakiHolepunchSession hp = cn_tao_phien_psn(token, &buoc, &err);

	pthread_mutex_lock(&g_cb_khoa);
	g_cb_dang = false;
	if(hp && g_cb_huy)
	{
		g_cb_huy = false;
		pthread_mutex_unlock(&g_cb_khoa);
		CHIAKI_LOGI(&g_log, "TU XA: da roi man choi tu xa -> bo phien vua chuan bi");
		chiaki_holepunch_session_fini(hp);
		return;
	}
	g_cb_huy = false;
	if(hp)
	{
		g_cb_hp = hp;
		snprintf(g_cb_token, sizeof(g_cb_token), "%s", token);
		g_cb_luc = cn_bay_ms();
		CHIAKI_LOGI(&g_log, "TU XA: da chuan bi san phien PSN (%u ms)", (unsigned)(g_cb_luc - t0));
	}
	else
		CHIAKI_LOGW(&g_log, "TU XA: chuan bi san loi (%s) - bam nut se lam lai tu dau", chiaki_error_string(err));
	pthread_mutex_unlock(&g_cb_khoa);
}

void cn_bo_chuan_bi_psn(void)
{
	pthread_mutex_lock(&g_cb_khoa);
	ChiakiHolepunchSession cu = g_cb_hp;
	g_cb_hp = NULL;
	if(g_cb_dang)
		g_cb_huy = true;
	pthread_mutex_unlock(&g_cb_khoa);
	if(cu)
	{
		CHIAKI_LOGI(&g_log, "TU XA: bo phien PSN chuan bi san");
		chiaki_holepunch_session_fini(cu);
	}
}

// lay phien chuan bi san neu con moi + cung ma dang nhap (cho toi da 12 giay neu dang chuan bi do)
static ChiakiHolepunchSession cn_lay_chuan_bi(const char *token)
{
	for(int i = 0; i < 120; i++)
	{
		pthread_mutex_lock(&g_cb_khoa);
		bool dang = g_cb_dang;
		pthread_mutex_unlock(&g_cb_khoa);
		if(!dang)
			break;
		if(i == 0)
			CHIAKI_LOGI(&g_log, "TU XA: dang chuan bi san -> cho chuan bi xong");
		usleep(100 * 1000);
	}
	pthread_mutex_lock(&g_cb_khoa);
	ChiakiHolepunchSession hp = NULL;
	if(g_cb_hp && !g_cb_dang)
	{
		uint64_t tuoi = cn_bay_ms() - g_cb_luc;
		if(strcmp(g_cb_token, token) == 0 && tuoi < CN_HAN_CHUAN_BI_MS)
		{
			hp = g_cb_hp;
			g_cb_hp = NULL;
			CHIAKI_LOGI(&g_log, "TU XA: dung phien PSN chuan bi san (%u ms truoc)", (unsigned)tuoi);
		}
	}
	ChiakiHolepunchSession cu = g_cb_hp;     // cu / khac ma dang nhap -> bo
	g_cb_hp = NULL;
	pthread_mutex_unlock(&g_cb_khoa);
	if(cu)
	{
		CHIAKI_LOGI(&g_log, "TU XA: phien chuan bi san da cu -> lam moi");
		chiaki_holepunch_session_fini(cu);
	}
	return hp;
}

void *cn_ket_noi_psn(const char *token, const char *duid_hex, const uint8_t tai_khoan[8], int fps, int do_phan_giai,
		int bitrate, cn_ham_hinh hinh, cn_ham_am_thanh am_thanh, cn_ham_su_kien su_kien, void *user,
		int *ma_loi, char *loi, size_t loi_size)
{
	*ma_loi = 0;
	uint8_t duid[32];
	if(hex_sang_byte(duid_hex, duid, sizeof(duid)) != 0)
	{
		*ma_loi = CN_LOI_KHAC;
		snprintf(loi, loi_size, "Mã PS5 không hợp lệ");
		return NULL;
	}
	Phien *p = calloc(1, sizeof(Phien));
	if(!p)
		return NULL;
	p->hinh = hinh;
	p->su_kien = su_kien;
	p->user = user;
	p->tu_xa = true;
	p->am_thanh = am_thanh;
	chiaki_controller_state_set_idle(&p->tay_cam);

	if(su_kien) su_kien(CN_SK_TIEN_DO, "1", user);   // dang mo duong qua Internet
	ChiakiErrorCode err = CHIAKI_ERR_SUCCESS;
	int buoc_loi = CN_LOI_KHAC;
	// 1.1.11: dung phien chuan bi san neu co; goi PS5 / duc lo loi voi phien chuan bi -> lam lai 1 lan tu dau
	ChiakiHolepunchSession hp = cn_lay_chuan_bi(token);
	for(int lan = 0; lan < 2; lan++)
	{
		bool dung_san = hp != NULL;
		uint64_t t_lan = cn_bay_ms();
		if(!hp)
		{
			chiaki_holepunch_ws_tra_loi(NULL, NULL);   // xoa ket qua cu
			hp = cn_tao_phien_psn(token, &buoc_loi, &err);
			if(!hp)
				break;
		}
		if(su_kien) su_kien(CN_SK_TIEN_DO, "2", user);   // dang danh thuc / goi PS5
		buoc_loi = CN_LOI_KHONG_DANH_THUC;
		err = chiaki_holepunch_session_start(hp, duid, CHIAKI_HOLEPUNCH_CONSOLE_TYPE_PS5);
		if(err == CHIAKI_ERR_SUCCESS)
		{
			if(su_kien) su_kien(CN_SK_TIEN_DO, "3", user);   // dang duc lo ket noi
			buoc_loi = CN_LOI_HOLEPUNCH;
			err = chiaki_holepunch_session_punch_hole(hp, CHIAKI_HOLEPUNCH_PORT_TYPE_CTRL);
		}
		if(err == CHIAKI_ERR_SUCCESS)
			break;
		chiaki_holepunch_session_fini(hp);
		hp = NULL;
		// chi lam lai khi loi co the do phien chuan bi da cu: duc lo hong (anh xa cong NAT het han) hoac Sony tu choi ngay (< 5 giay).
		// PS5 khong vao phien sau 30 giay thi khong lam lai (tranh bat Ban cho gap doi).
		if(!dung_san || (buoc_loi != CN_LOI_HOLEPUNCH && cn_bay_ms() - t_lan >= 5000))
			break;
		CHIAKI_LOGW(&g_log, "TU XA: phien chuan bi san loi (%s) -> lam lai tu dau", chiaki_error_string(err));
	}
	if(!hp)
	{
		if(err == CHIAKI_ERR_SUCCESS)
			err = CHIAKI_ERR_UNKNOWN;
		// tao phien PSN bi tu choi (HTTP) = ma dang nhap het han; buoc khac -> theo buoc dang lam
		*ma_loi = (buoc_loi == CN_LOI_PSN_HET_HAN && err != CHIAKI_ERR_HTTP_NONOK) ? CN_LOI_KHAC : buoc_loi;
		// 1.1.10: may chu thong bao cua Sony tra 403 (kem thoi gian cho) -> bao rieng
		int ma_http = 0, cho = 0;
		chiaki_holepunch_ws_tra_loi(&ma_http, &cho);
		if(buoc_loi == CN_LOI_PSN_HET_HAN && ma_http == 403)
		{
			*ma_loi = CN_LOI_SONY_TU_CHOI;
			snprintf(loi, loi_size, "%d", cho);
			free(p);
			return NULL;
		}
		snprintf(loi, loi_size, "%s", chiaki_error_string(err));
		free(p);
		return NULL;
	}

	ChiakiConnectInfo *ci = &p->ci;
	ci->ps5 = true;
	ci->host = NULL;
	memcpy(ci->psn_account_id, tai_khoan, CHIAKI_PSN_ACCOUNT_ID_SIZE);
	chiaki_connect_video_profile_preset(&ci->video_profile,
		do_phan_giai >= 1080 ? CHIAKI_VIDEO_RESOLUTION_PRESET_1080p : CHIAKI_VIDEO_RESOLUTION_PRESET_720p,
		fps >= 60 ? CHIAKI_VIDEO_FPS_PRESET_60 : CHIAKI_VIDEO_FPS_PRESET_30);
	if(bitrate > 0)
		ci->video_profile.bitrate = (unsigned)bitrate;
	ci->video_profile.codec = CHIAKI_CODEC_H264;
	ci->video_profile_auto_downgrade = true;
	ci->enable_keyboard = false;
	ci->enable_dualsense = false;
#if CHIAKI_LIB_ENABLE_OPUS
	ci->audio_video_disabled = am_thanh ? CHIAKI_NONE_DISABLED : CHIAKI_AUDIO_DISABLED;
#else
	ci->audio_video_disabled = CHIAKI_AUDIO_DISABLED;
#endif
	ci->auto_regist = false;
	ci->holepunch_session = hp;
	ci->packet_loss_max = 0.20;      // build 155: choi tu xa bao dung muc mat goi (toi da 20%) -> PS5 tu ha chat luong khi mang yeu, it giat
	ci->enable_idr_on_fec_failure = true;

	err = chiaki_session_init(&p->session, ci, &g_log);
	if(err != CHIAKI_ERR_SUCCESS)
	{
		*ma_loi = CN_LOI_KHAC;
		snprintf(loi, loi_size, "Không khởi tạo được phiên: %s", chiaki_error_string(err));
		chiaki_holepunch_session_fini(hp);
		free(p);
		return NULL;
	}
	ChiakiCtrlDisplaySink sink;
	memset(&sink, 0, sizeof(sink));
	sink.user = p;
	sink.cantdisplay_cb = khong_hien_cb;
	chiaki_session_ctrl_set_display_sink(&p->session, &sink);
	chiaki_session_set_event_cb(&p->session, su_kien_cb, p);
	chiaki_session_set_video_sample_cb(&p->session, hinh_cb, p);
#if CHIAKI_LIB_ENABLE_OPUS
	if(am_thanh)
	{
		chiaki_opus_decoder_init(&p->opus, &g_log);
		p->co_opus = true;
		chiaki_opus_decoder_set_cb(&p->opus, am_cai_dat_cb, am_khung_cb, p);
		ChiakiAudioSink as;
		chiaki_opus_decoder_get_sink(&p->opus, &as);
		chiaki_session_set_audio_sink(&p->session, &as);
	}
#endif
	if(su_kien) su_kien(CN_SK_TIEN_DO, "4", user);   // dang vao PS5
	err = chiaki_session_start(&p->session);
	if(err != CHIAKI_ERR_SUCCESS)
	{
		*ma_loi = CN_LOI_KHAC;
		snprintf(loi, loi_size, "Không kết nối được: %s", chiaki_error_string(err));
		chiaki_session_fini(&p->session);   // giai phong ca holepunch_session
#if CHIAKI_LIB_ENABLE_OPUS
		if(p->co_opus)
			chiaki_opus_decoder_fini(&p->opus);
#endif
		free(p);
		return NULL;
	}
	return p;
}

// build 156: xin PS5 gui khung hinh day du (quay lai tu nen: bo giai ma can khung moi)
void cn_xin_idr(void *phien)
{
	Phien *p = phien;
	if(!p)
		return;
	chiaki_session_request_idr(&p->session);
}

void cn_tay_cam(void *phien, uint32_t nut, uint8_t l2, uint8_t r2, int16_t lx, int16_t ly, int16_t rx, int16_t ry)
{
	Phien *p = phien;
	if(!p || !p->tu_xa)
		return;
	p->tay_cam.buttons = nut;
	p->tay_cam.l2_state = l2;
	p->tay_cam.r2_state = r2;
	p->tay_cam.left_x = lx;
	p->tay_cam.left_y = ly;
	p->tay_cam.right_x = rx;
	p->tay_cam.right_y = ry;
	chiaki_session_set_controller_state(&p->session, &p->tay_cam);
}

void cn_so_do(void *phien, int *ping_ms, double *mat_goi, double *bitrate_mbps)
{
	Phien *p = phien;
	if(ping_ms) *ping_ms = 0;
	if(mat_goi) *mat_goi = 0;
	if(bitrate_mbps) *bitrate_mbps = 0;
	if(!p)
		return;
	// build 155: ping do lien tuc (goi tin cay PS5 bao nhan); chua co mau thi dung so do luc vao
	uint64_t gan = p->session.stream_connection.takion.send_buffer.rtt_gan_ms;
	if(ping_ms) *ping_ms = gan > 0 ? (int)gan : (int)(p->session.rtt_us / 1000);
	if(mat_goi) *mat_goi = p->session.stream_connection.congestion_control.packet_loss;
	if(bitrate_mbps) *bitrate_mbps = p->session.stream_connection.measured_bitrate;
}
