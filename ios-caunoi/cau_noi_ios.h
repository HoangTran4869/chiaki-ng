// Cau noi chiaki-ng cho ung dung iPhone "Dich Phu De Game" - AGPL-3.0
// Dua tren chiaki-ng (https://github.com/streetpea/chiaki-ng). Ma nguon cau noi: thu muc ios-caunoi.
// Header nay KHONG dung kieu cua chiaki -> Swift goi thang duoc.
#ifndef CAU_NOI_IOS_H
#define CAU_NOI_IOS_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// su kien cua phien choi tu xa
enum
{
	CN_SK_DA_KET_NOI = 1,      // da vao duoc PS5
	CN_SK_KET_THUC = 2,        // phien ket thuc (chi_tiet = ly do)
	CN_SK_BI_CHAN_HINH = 3,    // PS5 dang mo noi dung duoc bao ve -> khong gui hinh
	CN_SK_HET_CHAN_HINH = 4,
	CN_SK_CAN_PIN = 5,         // PS5 bat ma PIN dang nhap Choi tu xa (chua ho tro)
	CN_SK_TIEN_DO = 6,         // 1.1.10 choi tu xa: buoc ket noi (chi_tiet = "1".."4")
	CN_SK_RUNG = 7             // 1.1.10 PS5 rung tay cam (chi_tiet = "trai,phai" 0..255)
};

// 1.1.10: ma loi khi choi tu xa qua PSN
enum
{
	CN_LOI_KHAC = 1,
	CN_LOI_HOLEPUNCH = 2,          // mang khong duc lo duoc (goi y bat UPnP)
	CN_LOI_KHONG_DANH_THUC = 3,    // PS5 khong tra loi / khong danh thuc duoc
	CN_LOI_PSN_HET_HAN = 4,        // ma dang nhap PSN het han
	CN_LOI_SONY_TU_CHOI = 5        // may chu thong bao Sony tra 403 (loi = so giay Sony yeu cau cho)
};

typedef void (*cn_ham_nhat_ky)(int muc, const char *tin, void *user);
// buf = 1 khung hinh H.264 dang Annex-B (chi dung trong luc goi, phai chep ra neu giu lai)
typedef void (*cn_ham_hinh)(const uint8_t *buf, size_t len, int32_t so_khung_mat, void *user);
typedef void (*cn_ham_su_kien)(int loai, const char *chi_tiet, void *user);

typedef struct
{
	bool ok;
	char regist_key[33];   // hex
	char morning[33];      // hex
	char ten_may[33];
	char loi[256];
} cn_ket_qua_ghep;

// goi 1 lan khi mo ung dung
int cn_khoi_dong(cn_ham_nhat_ky nhat_ky, void *user);

// ghep doi PS5 (chan toi da ~30 giay -> goi o luong phu)
int cn_ghep_doi(const char *ip, const uint8_t tai_khoan[8], uint32_t ma_pin, bool ps4, cn_ket_qua_ghep *kq);

// mo phien choi tu xa. Tra ve con tro phien (NULL = loi, xem loi)
void *cn_ket_noi(const char *ip, const char *regist_key_hex, const char *morning_hex, bool ps4, int fps,
		cn_ham_hinh hinh, cn_ham_su_kien su_kien, void *user, char *loi, size_t loi_size);

// 23/12: nhu cn_ket_noi nhung xin them TIENG GAME (PCM, xem cn_ham_am_thanh ben duoi). am_thanh = NULL -> khong tieng.
typedef void (*cn_ham_am_thanh)(const int16_t *pcm, size_t so_mau, int so_kenh, int tan_so, void *user);
void *cn_ket_noi_tieng(const char *ip, const char *regist_key_hex, const char *morning_hex, bool ps4, int fps,
		cn_ham_hinh hinh, cn_ham_am_thanh am_thanh, cn_ham_su_kien su_kien, void *user, char *loi, size_t loi_size);

// dong phien (chan toi khi xong)
void cn_ngat(void *phien);

// 23/12: cho PS5 vao che do nghi. CHI goi khi phien DA NOI (CN_SK da noi), truoc cn_ngat. 0 = da xep lenh gui.
int cn_cho_nghi(void *phien);

// Tim PS5 trong mang nha KHONG can quyen multicast: hoi rieng tung dia chi (x.x.x.1 -> .254)
// cua moi mang IPv4 noi bo cua may. Chan khoang `mili_giay` (vd 2000) -> goi o luong phu.
// Moi may tra loi -> goi `thay` (co the goi nhieu lan cho cung 1 may).
typedef void (*cn_ham_thay_may)(const char *ip, const char *ten, const char *loai, const char *trang_thai, void *user);
int cn_tim_ps5(int mili_giay, cn_ham_thay_may thay, void *user);

// ---------------------------------------------------------------- 1.1.10: choi tu xa khac mang (PSN)
// PCM 16-bit xen ke kenh (so_mau = so mau moi kenh). Chi dung trong luc goi.
typedef void (*cn_ham_ps5_psn)(const char *duid_hex, const char *ten, bool bat_choi_tu_xa, void *user);
// tep chung chi goc (PEM) cho ket noi HTTPS toi PSN (iPhone khong co kho mac dinh cho OpenSSL). Goi 1 lan sau cn_khoi_dong.
void cn_dat_ca(const char *duong_dan);
// 1.1.10: true = dang dung mang di dong -> bo qua buoc tim UPnP (nhanh hon ~2 giay)
void cn_bo_upnp(bool bo);
// 1.1.11: chuan bi san phien PSN (goi o luong nen khi mo man choi tu xa) / bo phien chuan bi (roi man)
void cn_chuan_bi_psn(const char *token);
void cn_bo_chuan_bi_psn(void);
// bat / tat nhat ky chi tiet (VERBOSE) - dung luc ket noi tu xa de do loi PSN
void cn_nhat_ky_chi_tiet(bool bat);
// liet ke PS5 gan voi tai khoan PSN (chan, goi o luong phu). 0 = ok, 2 = ma PSN bi tu choi (het han), 1 = loi khac
int cn_ds_ps5_psn(const char *token, cn_ham_ps5_psn thay, void *user, char *loi, size_t loi_size);
// mo phien qua Internet (chan toi khi duc lo xong, goi o luong phu). NULL = loi (ma_loi = CN_LOI_*)
// do_phan_giai: 720 / 1080; bitrate kbps (0 = mac dinh)
void *cn_ket_noi_psn(const char *token, const char *duid_hex, const uint8_t tai_khoan[8], int fps, int do_phan_giai,
		int bitrate, cn_ham_hinh hinh, cn_ham_am_thanh am_thanh, cn_ham_su_kien su_kien, void *user,
		int *ma_loi, char *loi, size_t loi_size);
// gui trang thai tay cam (chi phien tu xa). nut = bitmask kieu chiaki (CROSS=1, MOON=2, BOX=4, PYRAMID=8, trai=16, phai=32,
// len=64, xuong=128, L1=256, R1=512, L3=1024, R3=2048, OPTIONS=4096, SHARE=8192, TOUCHPAD=16384, PS=32768)
// build 156: xin PS5 gui khung hinh day du
void cn_xin_idr(void *phien);
void cn_tay_cam(void *phien, uint32_t nut, uint8_t l2, uint8_t r2, int16_t lx, int16_t ly, int16_t rx, int16_t ry);
// so do: ping (ms), ti le mat goi 0..1, bitrate do duoc (Mbps)
void cn_so_do(void *phien, int *ping_ms, double *mat_goi, double *bitrate_mbps);

#ifdef __cplusplus
}
#endif

#endif
