/* scand - 佳能 MG2400 扫描前端（静态 ARM，基于 SANE pixma 后端）
 *
 * 用法：
 *   scand -l                     列出设备
 *   scand -r 300 -m Color -w 210 -h 297 -o out.jpg
 *   scand -p 9101                启动 HTTP 扫描服务（网页点一下出图）
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#include <sane/sane.h>
#include "jpeglib.h"

/* pixma 后端的符号全部带 prefix，通过 -Dsane_xxx=sane_pixma_xxx 映射 */
extern SANE_Status sane_init(SANE_Int *, SANE_Auth_Callback);
extern void sane_exit(void);
extern SANE_Status sane_get_devices(const SANE_Device ***, SANE_Bool);
extern SANE_Status sane_open(SANE_String_Const, SANE_Handle *);
extern void sane_close(SANE_Handle);
extern const SANE_Option_Descriptor *sane_get_option_descriptor(SANE_Handle, SANE_Int);
extern SANE_Status sane_control_option(SANE_Handle, SANE_Int, SANE_Action, void *, SANE_Int *);
extern SANE_Status sane_get_parameters(SANE_Handle, SANE_Parameters *);
extern SANE_Status sane_start(SANE_Handle);
extern SANE_Status sane_read(SANE_Handle, SANE_Byte *, SANE_Int, SANE_Int *);
extern void sane_cancel(SANE_Handle);

static void die(const char *m)
{
    fprintf(stderr, "scand: %s\n", m);
    exit(2);
}

static int find_option(SANE_Handle h, int n, const char *name)
{
    int i;
    for (i = 0; i < n; i++) {
        const SANE_Option_Descriptor *d = sane_get_option_descriptor(h, i);
        if (d && d->name && !strcmp(d->name, name))
            return i;
    }
    return -1;
}

static void set_fixed(SANE_Handle h, int idx, double v)
{
    const SANE_Option_Descriptor *d = idx >= 0 ? sane_get_option_descriptor(h, idx) : NULL;
    if (!d)
        return;
    if (d->type != SANE_TYPE_FIXED) {
        SANE_Int iv = (SANE_Int)(v + 0.5);
        sane_control_option(h, idx, SANE_ACTION_SET_VALUE, &iv, NULL);
        return;
    } else {
        SANE_Fixed fv = SANE_FIX(v);
        sane_control_option(h, idx, SANE_ACTION_SET_VALUE, &fv, NULL);
    }
}

static void set_string(SANE_Handle h, int idx, const char *v)
{
    const SANE_Option_Descriptor *d = idx >= 0 ? sane_get_option_descriptor(h, idx) : NULL;
    if (!d)
        return;
    sane_control_option(h, idx, SANE_ACTION_SET_VALUE, (void *)v, NULL);
}

/* 扫一张图，写 JPEG 到 out。成功返回 0，失败返回负的错误码。 */
static int run_scan(double dpi, const char *mode, double w_mm, double h_mm,
                    int quality, const char *out)
{
    SANE_Int version = 0;
    const SANE_Device **devlist = NULL;
    SANE_Handle dev = NULL;
    SANE_Parameters p;
    SANE_Status st;
    int n = 0, num_opts, stride, comps, rows = 0, fill = 0, idle = 0;
    FILE *fp = NULL;
    unsigned char *line = NULL;
    struct jpeg_compress_struct cinfo;
    struct jpeg_error_mgr jerr;

    if (sane_init(&version, NULL) != SANE_STATUS_GOOD) {
        fprintf(stderr, "scand: sane_init failed\n");
        return -1;
    }
    if (sane_get_devices(&devlist, SANE_FALSE) != SANE_STATUS_GOOD || !devlist || !devlist[0]) {
        fprintf(stderr, "scand: no scanner found (USB 未连接或接口被占用)\n");
        sane_exit();
        return -2;
    }
    st = sane_open(devlist[0]->name, &dev);
    if (st != SANE_STATUS_GOOD) {
        fprintf(stderr, "scand: sane_open failed (%d)\n", st);
        sane_exit();
        return -3;
    }

    num_opts = 0;
    sane_control_option(dev, 0, SANE_ACTION_GET_VALUE, &num_opts, NULL);
    set_fixed(dev, find_option(dev, num_opts, "resolution"), dpi);
    set_string(dev, find_option(dev, num_opts, "mode"), mode);
    set_fixed(dev, find_option(dev, num_opts, "tl-x"), 0);
    set_fixed(dev, find_option(dev, num_opts, "tl-y"), 0);
    set_fixed(dev, find_option(dev, num_opts, "br-x"), w_mm);
    set_fixed(dev, find_option(dev, num_opts, "br-y"), h_mm);

    st = sane_start(dev);
    if (st != SANE_STATUS_GOOD) {
        fprintf(stderr, "scand: sane_start failed (%d)\n", st);
        sane_cancel(dev);
        sane_close(dev);
        sane_exit();
        return -4;
    }
    if (sane_get_parameters(dev, &p) != SANE_STATUS_GOOD || p.depth != 8) {
        fprintf(stderr, "scand: bad parameters (depth=%d)\n", p.depth);
        sane_cancel(dev);
        sane_close(dev);
        sane_exit();
        return -5;
    }

    comps = (p.format == SANE_FRAME_RGB) ? 3 : 1;
    stride = p.bytes_per_line;

    fp = fopen(out, "wb");
    if (!fp) {
        sane_cancel(dev);
        sane_close(dev);
        sane_exit();
        return -6;
    }

    memset(&cinfo, 0, sizeof cinfo);
    cinfo.err = jpeg_std_error(&jerr);
    jpeg_create_compress(&cinfo);
    jpeg_stdio_dest(&cinfo, fp);
    cinfo.image_width = p.pixels_per_line;
    cinfo.image_height = p.lines > 0 ? p.lines : (int)(h_mm / 25.4 * dpi + 0.5);
    if (cinfo.image_height <= 0)
        cinfo.image_height = 1;
    cinfo.input_components = comps;
    cinfo.in_color_space = comps == 3 ? JCS_RGB : JCS_GRAYSCALE;
    jpeg_set_defaults(&cinfo);
    jpeg_set_quality(&cinfo, quality, TRUE);
    jpeg_start_compress(&cinfo, TRUE);

    line = malloc(stride);
    if (!line) {
        fclose(fp);
        sane_cancel(dev);
        sane_close(dev);
        sane_exit();
        return -7;
    }

    for (;;) {
        SANE_Byte buf[65536];
        SANE_Int got = 0;
        int i;
        st = sane_read(dev, buf, sizeof buf, &got);
        if (st == SANE_STATUS_EOF)
            break;
        if (st != SANE_STATUS_GOOD) {
            fprintf(stderr, "scand: read status %d after %d rows\n", st, rows);
            break;
        }
        if (got == 0) {
            usleep(2000);
            if (++idle > 15000) {
                fprintf(stderr, "scand: stalled, abort\n");
                break;
            }
            continue;
        }
        idle = 0;
        for (i = 0; i < got; i++) {
            line[fill++] = buf[i];
            if (fill == stride) {
                unsigned char *row = line;
                jpeg_write_scanlines(&cinfo, &row, 1);
                rows++;
                fill = 0;
                if ((rows % 64) == 0)
                    fprintf(stderr, "\rscand: %d/%d rows", rows, cinfo.image_height);
            }
        }
    }

    jpeg_finish_compress(&cinfo);
    jpeg_destroy_compress(&cinfo);
    fclose(fp);
    free(line);
    sane_cancel(dev);
    sane_close(dev);
    sane_exit();
    fprintf(stderr, "\rscand: wrote %s (%dx%d px, %d rows)\n", out, p.pixels_per_line, cinfo.image_width, rows);
    return rows > 0 ? 0 : -8;
}

/* ---------------- HTTP 扫描服务 ---------------- */

static const char *PAGE_HTML =
"<!DOCTYPE html><html lang=\"zh-CN\"><head><meta charset=\"utf-8\">"
"<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
"<title>MG2400 扫描</title><style>"
"body{margin:0;font:15px/1.6 -apple-system,'Segoe UI',sans-serif;background:#f5f5f7;color:#1d1d1f}"
".wrap{max-width:860px;margin:0 auto;padding:28px 20px 60px}"
"h1{font-size:20px;font-weight:600;margin:0 0 4px}"
".sub{color:#86868b;font-size:13px;margin-bottom:22px}"
".card{background:#fff;border:1px solid #e5e5ea;border-radius:12px;padding:18px;margin-bottom:18px}"
".row{display:flex;gap:14px;flex-wrap:wrap;align-items:flex-end}"
".f{display:flex;flex-direction:column;gap:6px;font-size:13px;color:#6e6e73}"
"select,input{font:14px inherit;padding:7px 9px;border:1px solid #d2d2d7;border-radius:8px;background:#fff}"
"button{font:15px inherit;font-weight:600;padding:11px 22px;border:0;border-radius:9px;background:#0071e3;color:#fff;cursor:pointer}"
"button:disabled{background:#a1a1a6;cursor:default}"
".prev{text-align:center}.prev img{max-width:100%;border:1px solid #e5e5ea;border-radius:8px;margin-top:14px}"
"#msg{font-size:13px;color:#86868b;margin-top:10px;min-height:20px}"
"a.dl{display:inline-block;margin-top:12px;font-size:14px;color:#0071e3;text-decoration:none}"
"</style></head><body><div class=\"wrap\">"
"<h1>Canon MG2400 扫描</h1><div class=\"sub\">大麦盒子 DM1016 · 局域网扫描服务</div>"
"<div class=\"card\"><div class=\"row\">"
"<label class=\"f\">分辨率<select id=\"dpi\"><option>300</option><option>150</option><option>600</option><option>75</option></select></label>"
"<label class=\"f\">色彩<select id=\"mode\"><option>Color</option><option>Gray</option></select></label>"
"<label class=\"f\">页面<select id=\"size\"><option value=\"210,297\">A4 整页</option><option value=\"216,279\">Letter</option><option value=\"148,210\">A5</option><option value=\"105,148\">A6</option></select></label>"
"<button id=\"go\">扫描</button></div>"
"<div id=\"msg\">把纸放到扫描台上，点“扫描”。</div></div>"
"<div class=\"card prev\" id=\"box\" style=\"display:none\"><img id=\"img\"><br><a class=\"dl\" id=\"dl\">下载这张图</a></div>"
"</div><script>"
"var go=document.getElementById('go'),msg=document.getElementById('msg'),box=document.getElementById('box'),img=document.getElementById('img'),dl=document.getElementById('dl');"
"go.onclick=async function(){go.disabled=true;msg.textContent='正在扫描…';box.style.display='none';"
"var q='dpi='+dpi.value+'&mode='+mode.value+'&w='+size.value.split(',')[0]+'&h='+size.value.split(',')[1]+'&q=88';"
"try{var r=await fetch('/scan?'+q);if(!r.ok){var t=await r.text();throw new Error(t);}"
"var b=await r.blob(),url=URL.createObjectURL(b);img.src=url;dl.href=url;dl.download='scan_'+Date.now()+'.jpg';"
"box.style.display='block';msg.textContent='扫完了，'+Math.round(b.size/1024)+' KB';}"
"catch(e){msg.textContent='失败：'+e.message;}finally{go.disabled=false;}};"
"</script></body></html>";

static void send_all(int fd, const char *buf, size_t len)
{
    while (len > 0) {
        ssize_t k = send(fd, buf, len, 0);
        if (k <= 0)
            return;
        buf += k;
        len -= (size_t)k;
    }
}

static void send_text(int fd, int code, const char *msg)
{
    char head[256], body[512];
    int blen;
    snprintf(body, sizeof body, "%s\n", msg);
    blen = (int)strlen(body);
    snprintf(head, sizeof head,
             "HTTP/1.1 %d %s\r\nContent-Type: text/plain; charset=utf-8\r\n"
             "Content-Length: %d\r\nConnection: close\r\n\r\n",
             code, code == 200 ? "OK" : "Error", blen);
    send_all(fd, head, strlen(head));
    send_all(fd, body, blen);
}

static void send_page(int fd)
{
    char head[256];
    int blen = (int)strlen(PAGE_HTML);
    snprintf(head, sizeof head,
             "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
             "Content-Length: %d\r\nConnection: close\r\n\r\n", blen);
    send_all(fd, head, strlen(head));
    send_all(fd, PAGE_HTML, blen);
}

static void send_file(int fd, const char *path)
{
    struct stat sb;
    char head[256];
    FILE *f;
    char buf[8192];
    size_t k;

    if (stat(path, &sb) != 0) {
        send_text(fd, 404, "scan file missing");
        return;
    }
    f = fopen(path, "rb");
    if (!f) {
        send_text(fd, 500, "cannot open scan result");
        return;
    }
    snprintf(head, sizeof head,
             "HTTP/1.1 200 OK\r\nContent-Type: image/jpeg\r\n"
             "Content-Length: %ld\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",
             (long)sb.st_size);
    send_all(fd, head, strlen(head));
    while ((k = fread(buf, 1, sizeof buf, f)) > 0)
        send_all(fd, buf, k);
    fclose(f);
}

/* 从 query 串里取一个参数，找不到返回默认值 */
static const char *qarg(const char *q, const char *key, const char *def)
{
    static char val[64];
    size_t kl = strlen(key);
    const char *p = q;
    while (p && *p) {
        if (!strncmp(p, key, kl) && p[kl] == '=') {
            const char *v = p + kl + 1;
            size_t i = 0;
            while (v[i] && v[i] != '&' && i < sizeof val - 1) {
                val[i] = v[i];
                i++;
            }
            val[i] = 0;
            return val;
        }
        p = strchr(p, '&');
        if (p)
            p++;
    }
    return def;
}

static int serve(int port)
{
    int ls, fd, one = 1;
    struct sockaddr_in addr;
    char *req;

    ls = socket(AF_INET, SOCK_STREAM, 0);
    if (ls < 0)
        return -1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(ls, (struct sockaddr *)&addr, sizeof addr) < 0) {
        fprintf(stderr, "scand: bind %d failed: %s\n", port, strerror(errno));
        return -1;
    }
    listen(ls, 8);
    fprintf(stderr, "scand: listening on 0.0.0.0:%d\n", port);

    for (;;) {
        fd = accept(ls, NULL, NULL);
        if (fd < 0)
            continue;
        req = calloc(1, 4096);
        if (recv(fd, req, 4095, 0) > 0) {
            char *line = strchr(req, '\n');
            char path[512] = {0};
            char *q;
            if (line)
                *line = 0;
            if (sscanf(req, "GET %511s", path) == 1 && strncmp(path, "/scan", 5) == 0) {
                const char *q2 = strchr(path, '?');
                double dpi = 300, w = 210, h = 297;
                const char *mode = "Color";
                int quality = 88, rc;
                char out[128];
                if (q2) {
                    const char *v;
                    v = qarg(q2 + 1, "dpi", NULL);
                    if (v) dpi = atof(v);
                    v = qarg(q2 + 1, "mode", NULL);
                    if (v) mode = v;
                    v = qarg(q2 + 1, "w", NULL);
                    if (v) w = atof(v);
                    v = qarg(q2 + 1, "h", NULL);
                    if (v) h = atof(v);
                    v = qarg(q2 + 1, "q", NULL);
                    if (v) quality = atoi(v);
                }
                if (quality < 40) quality = 40;
                if (quality > 100) quality = 100;
                if (dpi < 75) dpi = 75;
                if (dpi > 600) dpi = 600;
                if (w <= 0 || w > 216) w = 216;
                if (h <= 0 || h > 297) h = 297;
                q = strchr(path, '.');
                snprintf(out, sizeof out, "/data/local/tmp/.scan_%d.jpg", (int)getpid());
                fprintf(stderr, "scand: request dpi=%g mode=%s %.0fx%.0fmm\n", dpi, mode, w, h);
                rc = run_scan(dpi, mode, w, h, quality, out);
                if (rc == 0)
                    send_file(fd, out);
                else
                    send_text(fd, 500, rc == -2 ? "scanner not found / busy" : "scan failed");
                unlink(out);
            } else if (strncmp(path, "/health", 7) == 0) {
                send_text(fd, 200, "ok");
            } else {
                send_page(fd);
            }
        }
        free(req);
        close(fd);
    }
    return 0;
}

int main(int argc, char **argv)
{
    double dpi = 300, w_mm = 210, h_mm = 297;
    const char *mode = "Color", *out = "out.jpg";
    int quality = 85, list_only = 0, port = 0, i;

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-r") && i + 1 < argc) dpi = atof(argv[++i]);
        else if (!strcmp(argv[i], "-m") && i + 1 < argc) mode = argv[++i];
        else if (!strcmp(argv[i], "-o") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(argv[i], "-q") && i + 1 < argc) quality = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-l")) list_only = 1;
        else if (!strcmp(argv[i], "-w") && i + 1 < argc) w_mm = atof(argv[++i]);
        else if (!strcmp(argv[i], "-h") && i + 1 < argc) h_mm = atof(argv[++i]);
        else if (!strcmp(argv[i], "-p") && i + 1 < argc) port = atoi(argv[++i]);
        else {
            printf("usage: scand [-l] [-r dpi] [-m Color|Gray] [-w mm] [-h mm] [-o out.jpg] [-q 1-100]\n"
                   "       scand -p 9101     # HTTP scan service\n");
            return 0;
        }
    }

    if (port > 0)
        return serve(port) ? 1 : 0;

    if (list_only) {
        SANE_Int version = 0;
        const SANE_Device **devlist = NULL;
        int n = 0;
        if (sane_init(&version, NULL) != SANE_STATUS_GOOD)
            die("sane_init failed");
        sane_get_devices(&devlist, SANE_FALSE);
        for (; devlist && devlist[n]; n++)
            fprintf(stderr, "  [%d] %s %s (%s)\n", n, devlist[n]->vendor, devlist[n]->model, devlist[n]->name);
        sane_exit();
        return n ? 0 : 1;
    }
    return run_scan(dpi, mode, w_mm, h_mm, quality, out) == 0 ? 0 : 1;
}
