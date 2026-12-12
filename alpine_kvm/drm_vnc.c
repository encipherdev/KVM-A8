#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

static int read_exact(int fd, void *buf, size_t n) {
    uint8_t *p = buf;
    while (n > 0) {
        ssize_t r = read(fd, p, n);
        if (r <= 0) return -1;
        p += r;
        n -= (size_t)r;
    }
    return 0;
}

static int write_exact(int fd, const void *buf, size_t n) {
    const uint8_t *p = buf;
    while (n > 0) {
        ssize_t w = write(fd, p, n);
        if (w <= 0) return -1;
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

struct dumb_fb {
    uint32_t handle, pitch, fb_id;
    uint64_t size;
    uint8_t *map;
};

static int create_dumb_fb(int drm_fd, uint32_t w, uint32_t h, struct dumb_fb *fb) {
    struct drm_mode_create_dumb creq = {0};
    creq.width = w;
    creq.height = h;
    creq.bpp = 32;
    if (drmIoctl(drm_fd, DRM_IOCTL_MODE_CREATE_DUMB, &creq) < 0) return -1;
    fb->handle = creq.handle;
    fb->pitch = creq.pitch;
    fb->size = creq.size;

    if (drmModeAddFB(drm_fd, w, h, 24, 32, fb->pitch, fb->handle, &fb->fb_id) < 0)
        return -1;

    struct drm_mode_map_dumb mreq = {0};
    mreq.handle = fb->handle;
    if (drmIoctl(drm_fd, DRM_IOCTL_MODE_MAP_DUMB, &mreq) < 0) return -1;

    fb->map = mmap(0, fb->size, PROT_READ | PROT_WRITE, MAP_SHARED, drm_fd, mreq.offset);
    if (fb->map == MAP_FAILED) return -1;
    memset(fb->map, 0xff, fb->size);
    return 0;
}

int main(int argc, char **argv) {
    const char *host = argc > 1 ? argv[1] : "127.0.0.1";
    int port = argc > 2 ? atoi(argv[2]) : 5900;

    int drm_fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
    if (drm_fd < 0) { perror("open /dev/dri/card0"); return 1; }

    drmModeRes *res = drmModeGetResources(drm_fd);
    if (!res) { perror("drmModeGetResources"); return 1; }

    drmModeConnector *conn = NULL;
    for (int i = 0; i < res->count_connectors; i++) {
        conn = drmModeGetConnector(drm_fd, res->connectors[i]);
        if (conn && conn->connection == DRM_MODE_CONNECTED && conn->count_modes > 0)
            break;
        if (conn) drmModeFreeConnector(conn);
        conn = NULL;
    }
    if (!conn) { fprintf(stderr, "No connected DRM connector\n"); return 1; }

    drmModeModeInfo mode = conn->modes[0];
    uint32_t crtc_id = 0;
    if (conn->encoder_id) {
        drmModeEncoder *enc = drmModeGetEncoder(drm_fd, conn->encoder_id);
        if (enc) { crtc_id = enc->crtc_id; drmModeFreeEncoder(enc); }
    }
    if (!crtc_id && res->count_crtcs > 0) crtc_id = res->crtcs[0];

    struct dumb_fb fbs[2];
    if (create_dumb_fb(drm_fd, mode.hdisplay, mode.vdisplay, &fbs[0]) < 0 ||
        create_dumb_fb(drm_fd, mode.hdisplay, mode.vdisplay, &fbs[1]) < 0) {
        perror("create_dumb_fb"); return 1;
    }

    if (drmModeSetCrtc(drm_fd, crtc_id, fbs[0].fb_id, 0, 0, &conn->connector_id, 1, &mode) < 0) {
        perror("drmModeSetCrtc"); return 1;
    }
    fprintf(stderr, "DRM %ux%u pitch=%u crtc=%u\n",
            mode.hdisplay, mode.vdisplay, fbs[0].pitch, crtc_id);

    int sock = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    inet_pton(AF_INET, host, &addr.sin_addr);
    if (connect(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("connect VNC"); return 1;
    }

    char banner[13] = {0};
    if (read_exact(sock, banner, 12) < 0) return 1;
    write_exact(sock, "RFB 003.008\n", 12);

    uint8_t nsec = 0;
    read_exact(sock, &nsec, 1);
    uint8_t secs[256];
    if (nsec > 0) read_exact(sock, secs, nsec);
    uint8_t chosen = 1;
    write_exact(sock, &chosen, 1);
    uint32_t auth_res = 0;
    read_exact(sock, &auth_res, 4);

    uint8_t shared = 1;
    write_exact(sock, &shared, 1);
    uint8_t srv_init[24];
    read_exact(sock, srv_init, 24);
    uint16_t vnc_w = (uint16_t)((srv_init[0] << 8) | srv_init[1]);
    uint16_t vnc_h = (uint16_t)((srv_init[2] << 8) | srv_init[3]);
    uint32_t name_len = ((uint32_t)srv_init[20] << 24) | ((uint32_t)srv_init[21] << 16) |
                        ((uint32_t)srv_init[22] << 8) | srv_init[23];
    if (name_len > 0) {
        char *nm = malloc(name_len);
        if (nm) { read_exact(sock, nm, name_len); free(nm); }
    }
    fprintf(stderr, "VNC connected: %ux%u\n", vnc_w, vnc_h);

    uint8_t spf[20] = {0};
    spf[0] = 0;
    spf[4] = 32; spf[5] = 24; spf[6] = 0; spf[7] = 1;
    spf[9] = 255; spf[11] = 255; spf[13] = 255;
    spf[14] = 16; spf[15] = 8; spf[16] = 0;
    write_exact(sock, spf, 20);

    uint8_t senc[8] = {2, 0, 0, 1, 0, 0, 0, 0};
    write_exact(sock, senc, 8);

    uint32_t *vnc_buf = calloc((size_t)vnc_w * vnc_h, 4);
    uint32_t stride32 = fbs[0].pitch / 4;
    uint32_t dw = mode.hdisplay, dh = mode.vdisplay;
    int rotate = (dw < dh && vnc_w > vnc_h);

    uint8_t inc = 0;
    int cur = 1;
    while (1) {
        uint8_t req[10] = {3, inc, 0, 0, 0, 0,
                           (uint8_t)(vnc_w >> 8), (uint8_t)(vnc_w & 0xff),
                           (uint8_t)(vnc_h >> 8), (uint8_t)(vnc_h & 0xff)};
        if (write_exact(sock, req, 10) < 0) break;
        inc = 1;

        uint8_t msg_type;
        if (read_exact(sock, &msg_type, 1) < 0) break;
        if (msg_type == 0) {
            uint8_t pad_nrects[3];
            if (read_exact(sock, pad_nrects, 3) < 0) break;
            uint16_t nrects = (uint16_t)((pad_nrects[1] << 8) | pad_nrects[2]);
            for (uint16_t r = 0; r < nrects; r++) {
                uint8_t hdr[12];
                if (read_exact(sock, hdr, 12) < 0) goto out;
                uint16_t rx = (uint16_t)((hdr[0] << 8) | hdr[1]);
                uint16_t ry = (uint16_t)((hdr[2] << 8) | hdr[3]);
                uint16_t rw = (uint16_t)((hdr[4] << 8) | hdr[5]);
                uint16_t rh = (uint16_t)((hdr[6] << 8) | hdr[7]);
                for (uint16_t y = 0; y < rh; y++) {
                    if ((size_t)(ry + y) < vnc_h && (size_t)(rx + rw) <= vnc_w) {
                        if (read_exact(sock, &vnc_buf[(size_t)(ry + y) * vnc_w + rx],
                                       (size_t)rw * 4) < 0) goto out;
                    }
                }
            }
            uint32_t *dst = (uint32_t *)fbs[cur].map;
            if (rotate) {
                for (uint32_t py = 0; py < dh; py++) {
                    uint32_t sx = (py * vnc_w) / dh;
                    uint32_t *row = dst + (size_t)py * stride32;
                    for (uint32_t px = 0; px < dw; px++) {
                        uint32_t sy = ((dw - 1 - px) * vnc_h) / dw;
                        row[px] = 0xff000000u | vnc_buf[(size_t)sy * vnc_w + sx];
                    }
                }
            } else {
                for (uint32_t py = 0; py < dh; py++) {
                    uint32_t sy = (py * vnc_h) / dh;
                    uint32_t *row = dst + (size_t)py * stride32;
                    for (uint32_t px = 0; px < dw; px++) {
                        uint32_t sx = (px * vnc_w) / dw;
                        row[px] = 0xff000000u | vnc_buf[(size_t)sy * vnc_w + sx];
                    }
                }
            }
            if (drmModePageFlip(drm_fd, crtc_id, fbs[cur].fb_id, 0, NULL) < 0) {
                drmModeSetCrtc(drm_fd, crtc_id, fbs[cur].fb_id, 0, 0, &conn->connector_id, 1, &mode);
            }
            cur ^= 1;
        } else if (msg_type == 1) {
            uint8_t hdr[5]; read_exact(sock, hdr, 5);
            uint16_t nc = (uint16_t)((hdr[3] << 8) | hdr[4]);
            for (uint16_t i = 0; i < nc; i++) { uint8_t c[6]; read_exact(sock, c, 6); }
        } else if (msg_type == 3) {
            uint8_t hdr[7]; read_exact(sock, hdr, 7);
            uint32_t len = ((uint32_t)hdr[3] << 24) | ((uint32_t)hdr[4] << 16) |
                           ((uint32_t)hdr[5] << 8) | hdr[6];
            char tmp[256];
            while (len > 0) {
                size_t chunk = len > sizeof(tmp) ? sizeof(tmp) : len;
                read_exact(sock, tmp, chunk);
                len -= (uint32_t)chunk;
            }
        }
        usleep(50000);
    }
out:
    return 0;
}
