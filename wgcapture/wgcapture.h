/*
 * wgcapture.dll 公開ヘッダー
 *
 * Windows Graphics Capture を C 言語形式の関数で利用するための API。
 * 呼び出し規約はすべて __stdcall (WGC_CALL)。構造体のメンバーはすべて 4 バイトで、
 * x86 / x64 でレイアウトは同じ。
 *
 * 基本的な使い方
 *   WGC_Session* w = WGC_Session_CreateForWindow(hwnd, NULL);   // セッションを開始し、以後最新フレームを保持し続ける
 *   if (WGC_Session_GetStatus(w) == WGC_STATUS_OK) {
 *       WGC_Image* img = WGC_Session_Capture(w, NULL); // 保持している最新フレームを読み出す
 *       if (WGC_Image_GetStatus(img) == WGC_STATUS_OK) {
 *           ... WGC_Image_CopyTo ...
 *       }
 *       WGC_Image_Release(img);
 *   }
 *   WGC_Session_Release(w);
 *
 * Create / Capture は失敗時も NULL を返さない。結果は GetStatus で確認する。
 * すべての関数は NULL を受け付ける (Release は何もしない、取得系は WGC_STATUS_INVALID_ARGUMENT や 0 を返す)。
 * WGC_Image は作成元の WGC_Session を解放した後も使用できる。
 *
 * スレッド: 同じ WGC_Session に対する Capture / GetStatus は複数のスレッドから同時に呼べる。同じ WGC_Image の取得系・CopyTo も同様。
 * WGC_GetVersion / WGC_IsSupported / WGC_WarmUp は、どのスレッドからでも同時に呼べる。
 * Release は、そのハンドルに対する他の呼び出しがすべて終わってから呼ぶこと。
 * 非表示のウィンドウ: 環境によっては OS が拒否し、Create が WGC_STATUS_INVALID_WINDOW (HRESULT は E_INVALIDARG) になる。
 * 作成できた環境ではキャプチャもでき、DWM が保持している内容が返る。表示中に作成した後で非表示にした場合は、保持している最新フレームが返る。
 * ただし作成後に最大化・復元してから非表示にすると、環境によっては、再び表示するまで Capture が WGC_STATUS_INVALID_WINDOW になることがある (WGC_Session はそのまま使える)。
 * 表示した直後 (DWM がまだ一度も合成していない) のウィンドウは、最初のフレームが空 (全画素 0) のことがある。
 * WGC_Session の作成は 2 回目以降は速い (D3D デバイスと、プライマリモニターの GraphicsCaptureItem 1 つをプロセス内で保持するため。初回は 100ms 以上)。
 * 初回の遅さは、アプリの起動直後などに WGC_WarmUp を別スレッドで呼んでおくと避けられる。
 * 保持する item にはセッションを作らないので、キャプチャは行われず枠も表示されない。
 */
#pragma once

#include <windows.h>

#ifdef WGCAPTURE_EXPORTS
#define WGC_API
#else
#define WGC_API __declspec(dllimport)
#endif

#define WGC_CALL __stdcall

#ifdef __cplusplus
extern "C" {
#endif

/* API バージョン (上位 16bit: メジャー, 下位 16bit: マイナー) */
#define WGC_API_VERSION 0x00000004u

/* ---- ステータスコード ---- */
#define WGC_STATUS_OK                  0u  /* 成功 */
#define WGC_STATUS_INVALID_ARGUMENT    1u  /* 引数が不正 (NULL、構造体サイズ、未知の値など) */
#define WGC_STATUS_NOT_SUPPORTED       2u  /* この環境では Windows Graphics Capture を利用できない */
#define WGC_STATUS_INVALID_WINDOW      3u  /* ウィンドウハンドルが無効、またはキャプチャできないウィンドウ */
#define WGC_STATUS_WINDOW_CLOSED       4u  /* 対象ウィンドウが閉じられた */
#define WGC_STATUS_MINIMIZED           5u  /* 対象ウィンドウが最小化されている */
#define WGC_STATUS_NO_FRAME            6u  /* タイムアウトまでに最初のフレームが届かなかった */
#define WGC_STATUS_TIMEOUT             7u  /* WGC_CAPTURE_WAIT_NEW_FRAME 指定時、新しいフレームが届かなかった */
#define WGC_STATUS_EMPTY_REGION        8u  /* キャプチャ領域の大きさが 0 */
#define WGC_STATUS_BUFFER_TOO_SMALL    9u  /* WGC_Image_CopyTo のバッファが小さい */
#define WGC_STATUS_OUT_OF_MEMORY      10u  /* メモリ不足 */
#define WGC_STATUS_DEVICE_LOST        11u  /* GPU デバイスが失われた。WGC_Session を作り直すこと */
#define WGC_STATUS_ERROR              12u  /* その他のエラー。詳細は GetHResult */

/* ---- ピクセルフォーマット ---- */
#define WGC_FORMAT_DEFAULT  0u  /* 既定 (WGC_FORMAT_BGRA8) */
#define WGC_FORMAT_BGRA8    1u  /* 8bit x 4, メモリ上の並びは B,G,R,A (GDI+ の Format32bppArgb と同じ) */
#define WGC_FORMAT_RGBA8    2u  /* 8bit x 4, メモリ上の並びは R,G,B,A */
#define WGC_FORMAT_BGR24    3u  /* 8bit x 3, メモリ上の並びは B,G,R (GDI+ の Format24bppRgb と同じ) */
#define WGC_FORMAT_RGBA16F  4u  /* 16bit 浮動小数 x 4, R,G,B,A。scRGB (リニア, 1.0 = 80 nit)。WGC_SESSION_HDR 指定時のみ (未指定なら WGC_STATUS_INVALID_ARGUMENT) */

/* HDR (WGC_SESSION_HDR) で受け取ったフレームを 8bit 形式で取得すると、そのフレームが届いた時点のモニターの
   SDR 白レベル (「SDR コンテンツの明るさ」) を 1.0 として 0〜1 に切り詰め、sRGB ガンマをかけて変換する
   (半透明の画素は、アルファで割った色を変換してからアルファをかけ直す。結果は BGRA8 と同じく乗算済みアルファ)。HDR を指定しない場合は OS が SDR に変換したフレームを受け取る。
   注意: 「SDR コンテンツの明るさ」を変えた直後は、変更前の明るさのまま描かれたフレームが届くことがあり (フレームにはどの明るさで
   描かれたかの情報がない)、対象ウィンドウが描き直されるまで 8bit への変換結果が明るすぎ/暗すぎになる。
   8bit の画像だけが必要なら WGC_SESSION_HDR を指定しない方が確実 */

/* ---- キャプチャ領域 ---- */
#define WGC_REGION_WINDOW   0u  /* ウィンドウ全体 (DWM の拡張フレーム境界、影を除く) */
#define WGC_REGION_CLIENT   1u  /* クライアント領域 */

/* ---- WGC_SessionOptions.flags ---- */
#define WGC_SESSION_SHOW_BORDER     0x00000001u  /* キャプチャ中を示す枠を表示する (既定は非表示。OS が非対応なら常に表示) */
#define WGC_SESSION_CAPTURE_CURSOR  0x00000002u  /* マウスカーソルを画像に含める */
#define WGC_SESSION_HDR             0x00000004u  /* フレームを 16bit 浮動小数 (scRGB) で受け取る。WGC_FORMAT_RGBA16F を使うときに指定 */

/* ---- WGC_CaptureOptions.flags ---- */
#define WGC_CAPTURE_WAIT_NEW_FRAME 0x00000001u  /* 呼び出し後に届く新しいフレームを待つ (既定は保持中の最新フレームを即時に返す) */

typedef struct WGC_SessionOptions
{
    DWORD size;   /* sizeof(WGC_SessionOptions) */
    DWORD flags;  /* WGC_SESSION_* の組み合わせ */
} WGC_SessionOptions;

typedef struct WGC_CaptureOptions
{
    DWORD size;       /* sizeof(WGC_CaptureOptions) */
    DWORD region;     /* WGC_REGION_* */
    DWORD format;     /* WGC_FORMAT_* */
    DWORD flags;      /* WGC_CAPTURE_* の組み合わせ */
    DWORD timeoutMs;  /* フレームを待つ最大時間 (ms)。0 なら既定値 (1000ms)。最大化・復元の後や、画面より大きく広げた後の Capture は、これより長く (1 秒程度まで) 待つことがある */
} WGC_CaptureOptions;

typedef struct WGC_Session WGC_Session;
typedef struct WGC_Image WGC_Image;

/* DLL の API バージョンを返す */
WGC_API DWORD WGC_CALL WGC_GetVersion(void);

/* この環境で Windows Graphics Capture が利用可能なら TRUE を返す */
WGC_API BOOL WGC_CALL WGC_IsSupported(void);

/* 最初の WGC_Session_CreateForWindow で行う、プロセスに 1 回だけ必要な初期化 (D3D デバイスの作成など) を先に済ませる。
   キャプチャは行わない。完了まで 100ms 以上かかることがあるので、UI スレッド以外から呼ぶとよい。2 回目以降はすぐ戻る。
   呼ばなくても、失敗しても動作には影響しない (最初の作成時に初期化する)。実行中に他のスレッドから WGC_Session を作成してもよい。
   WGC_STATUS_OK / WGC_STATUS_NOT_SUPPORTED / その他の失敗の理由を返す。DllMain からは呼ばないこと */
WGC_API DWORD WGC_CALL WGC_WarmUp(void);

/* ---- WGC_Session ---- */

/* hwnd のキャプチャを開始する。options は NULL 可 (既定値)。NULL は返さない */
WGC_API WGC_Session* WGC_CALL WGC_Session_CreateForWindow(HWND hwnd, const WGC_SessionOptions* options);

/* キャプチャを停止して解放する */
WGC_API void WGC_CALL WGC_Session_Release(WGC_Session* session);

/* 作成結果、または現在の状態 (対象ウィンドウが閉じられた等) を返す。作成後に WGC_STATUS_OK 以外になったら、
   以後の Capture は成功しないので WGC_Session を解放すること (対象ウィンドウが残っていれば作り直せる) */
WGC_API DWORD WGC_CALL WGC_Session_GetStatus(WGC_Session* session);

/* 直近のエラーの HRESULT を返す (エラーがなければ S_OK) */
WGC_API HRESULT WGC_CALL WGC_Session_GetHResult(WGC_Session* session);

/* 最新フレームを読み出す。options は NULL 可 (既定値)。NULL は返さない */
WGC_API WGC_Image* WGC_CALL WGC_Session_Capture(WGC_Session* session, const WGC_CaptureOptions* options);

/* ---- WGC_Image ---- */

WGC_API void WGC_CALL WGC_Image_Release(WGC_Image* image);
WGC_API DWORD WGC_CALL WGC_Image_GetStatus(WGC_Image* image);
WGC_API HRESULT WGC_CALL WGC_Image_GetHResult(WGC_Image* image);
WGC_API DWORD WGC_CALL WGC_Image_GetFormat(WGC_Image* image);
WGC_API DWORD WGC_CALL WGC_Image_GetWidth(WGC_Image* image);
WGC_API DWORD WGC_CALL WGC_Image_GetHeight(WGC_Image* image);

/* ピクセルデータを dst へコピーする。dst の行間隔は dstStride バイト、全体の大きさは dstSize バイト。
   dstStride は 幅 x 1 ピクセルのバイト数 以上、dstSize は dstStride x (高さ - 1) + 幅 x 1 ピクセルのバイト数 以上が必要 */
WGC_API DWORD WGC_CALL WGC_Image_CopyTo(WGC_Image* image, void* dst, DWORD dstStride, DWORD dstSize);

#ifdef __cplusplus
}
#endif
