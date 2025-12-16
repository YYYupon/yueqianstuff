#include <stdio.h>
#include "jpeglib.h"
#include "yuyv.h"
#include "lcd.h"
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <strings.h>
#include <linux/input.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <linux/videodev2.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include <sys/time.h>

int get_picture_flag = 0;//设置拍照变量
int ts_x, ts_y;
#define WIDTH   800
#define HEIGHT  480
#define BLUE    0,0,255,0
#define GREEN   0,255,0,0

char *share_addr1 = NULL;
int count = 0;
int sr4_fd = -1;
int beep_fd = -1;
int time_zj = 0;
unsigned int dist_mm = 0;
int disten = 0;
#define GEC6818_SR4     _IOR('S',0,unsigned int)

// 像素设置宏
#define SET_PIXEL(x, y, r, g, b, a) do { \
    int idx = 4*(x) + WIDTH*4*(y); \
    share_addr1[idx] = r; \
    share_addr1[idx+1] = g; \
    share_addr1[idx+2] = b; \
    share_addr1[idx+3] = a; \
} while(0)

//蜂鸣器控制线程
void * beep_thread(void *arg) 
{
    printf("beep_thread start\n");
    for(int z = 0; z < count; z++)
    {    
        ioctl(beep_fd, 0, 1);  // 开启蜂鸣器
        usleep(time_zj * 1000); // 转换为毫秒
        ioctl(beep_fd, 1, 1);  // 关闭蜂鸣器
        usleep(time_zj * 1000); // 转换为毫秒
    }
    return NULL;
}

// 绘制水平线段（带高度）
void DrawHorizontalBand(int y, int thickness, int xstart, int xend, int r, int g, int b, int a) {
    // 边界检查
    if (y < 0 || y >= HEIGHT) return;
    xstart = (xstart < 0) ? 0 : (xstart >= WIDTH) ? WIDTH-1 : xstart;
    xend = (xend < 0) ? 0 : (xend >= WIDTH) ? WIDTH-1 : xend;
    
    if (xstart > xend) {
        int tmp = xstart;
        xstart = xend;
        xend = tmp;
    }
    
    // 绘制带状区域
    for (int dy = 0; dy < thickness; dy++) {
        int current_y = y + dy;
        if (current_y >= HEIGHT) break;
        
        for (int x = xstart; x <= xend; x++) {
            SET_PIXEL(x, current_y, r, g, b, a);
        }
    }
}

// 绘制文本函数
void DrawText(int x, int y, const char *text, int r, int g, int b) {
    // 简单的文本绘制实现
    int len = strlen(text);
    for (int i = 0; i < len && x + i * 8 < WIDTH; i++) {
        char c = text[i];
        // 简单的8x8字符绘制
        for (int dy = 0; dy < 8; dy++) {
            for (int dx = 0; dx < 8; dx++) {
                if (x + i * 8 + dx < WIDTH && y + dy < HEIGHT) {
                    SET_PIXEL(x + i * 8 + dx, y + dy, r, g, b, 0);
                }
            }
        }
    }
}

int Draw_a_reversing_image_line(void) {
    // 绘制所有水平线段
    DrawHorizontalBand(323, 6, 100, 250, BLUE);   // 上蓝线左
    DrawHorizontalBand(323, 6, 550, 706, BLUE);   // 上蓝线右
    DrawHorizontalBand(253, 6, 144, 280, BLUE);   // 中蓝线左
    DrawHorizontalBand(253, 6, 520, 660, BLUE);   // 中蓝线右
    DrawHorizontalBand(183, 6, 186, 300, GREEN);  // 下绿线左
    DrawHorizontalBand(183, 6, 500, 618, GREEN);  // 下绿线右
    DrawHorizontalBand(101, 6, 238, 568, GREEN);  // 底部绿线
    
    // 读取超声波距离
    ioctl(sr4_fd, GEC6818_SR4, &dist_mm);
    disten = dist_mm / 3 / 10;  // 转换为厘米
    
    // 显示距离信息
    char dist_str[50];
    snprintf(dist_str, sizeof(dist_str), "Distance: %d cm", disten);
    DrawText(50, 30, dist_str, 255, 255, 255);
    
    // 报警逻辑
    if(disten < 20 && disten > 0) {
        count = 10;
        time_zj = 1000;  // 1000ms间隔
        pthread_t beep_tid;
        pthread_create(&beep_tid, NULL, beep_thread, NULL);
        pthread_detach(beep_tid);  // 分离线程，自动回收资源
        
        // 显示警告信息
        DrawText(50, 50, "WARNING: Too Close!", 255, 0, 0);
    } else if(disten < 50 && disten >= 20) {
        count = 2;
        time_zj = 5000;  // 5000ms间隔
        pthread_t beep_tid;
        pthread_create(&beep_tid, NULL, beep_thread, NULL);
        pthread_detach(beep_tid);
        
        DrawText(50, 50, "CAUTION: Close!", 255, 255, 0);
    } else {
        DrawText(50, 50, "SAFE", 0, 255, 0);
    }
    
    return 0;
}

// 实时监控函数
void *real_time_yuyv(void *arg)
{
    // 定义结构体变量
    struct jpg_data video_buf;
    
    // 初始化LCD
    lcd_open();
    mmap_lcd();
    
    // 初始化摄像头
    linux_v4l2_yuyv_init("/dev/video7");
    
    // 开启摄像头捕捉
    linux_v4l2_start_yuyv_capturing();
    
    int fd;
    static int jpg_num = 0;
    char pic_name[50];
    
    // 创建图片保存目录
    system("mkdir -p /video_jpg");
    
    while(1)
    {
        // 获取摄像头捕捉的画面
        linux_v4l2_get_yuyv_data(&video_buf);
    
        // 显示摄像头捕捉的画面
        show_video_data(0, 0, video_buf.jpg_data, video_buf.jpg_size);
        
        // 绘制倒车辅助线
        Draw_a_reversing_image_line();
        
        printf("Distance = %d cm\n", disten);
        
        if(get_picture_flag == 1) // 如果点击抓拍，保存图片信息
        {
            // 创建一个新的文件
            bzero(pic_name, sizeof(pic_name));
            sprintf(pic_name, "/video_jpg/%d.jpg", jpg_num++);
            
            fd = open(pic_name, O_RDWR | O_CREAT, 0777);
            if(fd == -1)
            {
                perror("create jpg failed");
            }
            else
            {
                write(fd, video_buf.jpg_data, video_buf.jpg_size);
                close(fd);
                printf("Photo saved: %s\n", pic_name);
            }
            
            get_picture_flag = 0;
        }
        
        usleep(16666); // 约60FPS
    }
    
    // 摄像头解除初始化
    linux_v4l2_yuyv_quit();
    lcd_close();
    
    return NULL;
}

// 获取触摸屏坐标
void get_ts(void)
{
    int ts_fd = open("/dev/input/event0", O_RDWR);
    if(ts_fd < 0) {
        perror("open touchscreen failed");
        return;
    }
    
    struct input_event ts_event;
    while(1) {
        if(read(ts_fd, &ts_event, sizeof(ts_event)) == sizeof(ts_event)) {
            if(ts_event.type == EV_ABS) {
                if(ts_event.code == ABS_X) {
                    // 触摸屏分辨率1024x600，映射到800x480
                    ts_x = ts_event.value * 800 / 1024;
                } else if(ts_event.code == ABS_Y) {
                    ts_y = ts_event.value * 480 / 600;
                }
            } else if(ts_event.type == EV_KEY && ts_event.code == BTN_TOUCH) {
                if(ts_event.value == 1) {
                    printf("Touch at: (%d, %d)\n", ts_x, ts_y);
                    
                    // 如果点击右上角区域(720-800, 0-240)，触发拍照
                    if(ts_x > 720 && ts_x < 800 && ts_y > 0 && ts_y < 240) {
                        get_picture_flag = 1;
                        printf("Capture photo triggered!\n");
                    }
                }
            }
        }
        usleep(10000); // 10ms读取间隔
    }
    
    close(ts_fd);
}

// 触摸屏线程函数
void *ts_thread(void *arg)
{
    get_ts();
    return NULL;
}

int main()
{
    printf("Starting Reverse Monitoring System...\n");
    
    // 打开LCD设备并映射显存
    int fd = open("/dev/fb0", O_RDWR);
    if(fd < 0) {
        perror("open LCD failed");
        return -1;
    }
    
    share_addr1 = mmap(NULL, 800 * 480 * 4, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if(share_addr1 == MAP_FAILED) {
        perror("mmap LCD failed");
        close(fd);
        return -1;
    }
    
    // 打开超声波传感器
    sr4_fd = open("/dev/sr4_drv", O_RDWR);
    if(sr4_fd < 0) {
        perror("open sr4_drv fail");
    } else {
        printf("Ultrasonic sensor opened successfully\n");
    }
    
    // 打开蜂鸣器
    beep_fd = open("/dev/beep", O_RDWR);
    if(beep_fd < 0) {
        perror("open beep fail");
    } else {
        printf("Buzzer opened successfully\n");
    }
    
    // 创建线程
    pthread_t video_tid, ts_tid;
    
    // 创建视频监控线程
    if(pthread_create(&video_tid, NULL, real_time_yuyv, NULL) != 0) {
        perror("create video thread failed");
        return -1;
    }
    
    // 创建触摸屏线程
    if(pthread_create(&ts_tid, NULL, ts_thread, NULL) != 0) {
        perror("create touchscreen thread failed");
        return -1;
    }
    
    printf("System started successfully!\n");
    printf("Touch top-right corner (720-800, 0-240) to take photo\n");
    
    // 等待线程结束
    pthread_join(video_tid, NULL);
    pthread_join(ts_tid, NULL);
    
    // 清理资源
    if(share_addr1 != NULL) {
        munmap(share_addr1, 800 * 480 * 4);
    }
    if(fd >= 0) {
        close(fd);
    }
    if(sr4_fd >= 0) {
        close(sr4_fd);
    }
    if(beep_fd >= 0) {
        close(beep_fd);
    }
    
    printf("System shutdown.\n");
    return 0;
}
