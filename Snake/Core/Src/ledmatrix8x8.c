#include "ledmatrix8x8.h"
#include <string.h>
static uint8_t levels(uint8_t mask, bool high) { return high ? mask : (uint8_t)~mask; }
static uint8_t bit(unsigned x) { return (uint8_t)(1U<<x); }
static bool pixel(const pd_led8_frame_t *f,unsigned x,unsigned y) { return (f->row[y]&bit(x))!=0U; }
static void put(pd_led8_frame_t *f,unsigned x,unsigned y,bool on)
{
    if(on) f->row[y]=(uint8_t)(f->row[y]|bit(x));
    else f->row[y]=(uint8_t)(f->row[y]&(uint8_t)~bit(x));
}
static void rows(pd_led8_t *d,uint8_t m) { d->io.rows(d->io.ctx,levels(m,d->io.row_high)); }
static void cols(pd_led8_t *d,uint8_t m) { d->io.cols(d->io.ctx,levels(m,d->io.col_high)); }
static void prepare(pd_led8_t *d,uint32_t now)
{
    rows(d,0U); /* Never change column levels with any row enabled. */
    if(d->row==0U && d->pending_valid) { d->front=d->pending; d->pending_valid=false; }
    cols(d,d->front.row[d->row]);
    d->slot_us=now;
    d->off_us=(uint16_t)(d->io.blank_us+((uint32_t)(d->io.row_us-d->io.blank_us)*d->brightness)/255U);
    d->phase=0U;
}
pd_status_t pd_led8_init(pd_led8_t *d,const pd_led8_gpio_t *io)
{
    if(!d||!io||!io->rows||!io->cols)return PD_EINVAL;
    if(io->row_us<100U||io->row_us>10000U||io->blank_us==0U||io->blank_us>=io->row_us)return PD_ERANGE;
    const pd_led8_gpio_t cfg=*io;
    *d=(pd_led8_t){0}; d->io=cfg; d->brightness=255U;
    rows(d,0U); cols(d,0U); d->initialized=true;
    return PD_OK;
}
pd_status_t pd_led8_start(pd_led8_t *d,uint32_t now)
{
    if(!d||!d->initialized)return PD_ENOTREADY;
    if(d->running)return PD_EBUSY;
    d->running=true; d->row=0U; prepare(d,now); return PD_OK;
}
pd_status_t pd_led8_stop(pd_led8_t *d)
{
    if(!d||!d->initialized)return PD_ENOTREADY;
    rows(d,0U); cols(d,0U); d->running=false; d->phase=2U; return PD_OK;
}
pd_status_t pd_led8_present(pd_led8_t *d,const pd_led8_frame_t *f)
{
    if(!d||!f)return PD_EINVAL;
    if(!d->initialized)return PD_ENOTREADY;
    d->pending=*f; d->pending_valid=true; return PD_OK;
}
pd_status_t pd_led8_brightness(pd_led8_t *d,uint8_t b)
{
    if(!d||!d->initialized)return PD_ENOTREADY;
    d->brightness=b;
    if(b==0U){ rows(d,0U); d->phase=2U; }
    return PD_OK;
}
pd_status_t pd_led8_service(pd_led8_t *d,uint32_t now)
{
    if(!d||!d->initialized||!d->running)return PD_ENOTREADY;
    const uint32_t elapsed=now-d->slot_us;
    if(elapsed>=d->io.row_us){ d->row=(uint8_t)((d->row+1U)%8U); prepare(d,now); }
    else if(elapsed>=d->off_us || d->brightness==0U){
        if(d->phase!=2U){ rows(d,0U); d->phase=2U; }
    } else if(d->phase==0U && elapsed>=d->io.blank_us){
        if(d->front.row[d->row]!=0U)rows(d,bit(d->row));
        d->phase=1U;
    }
    return PD_OK;
}
pd_status_t pd_led8_clear(pd_led8_frame_t *f,bool on)
{
    if(!f)return PD_EINVAL;
    (void)memset(f->row,on?255:0,sizeof f->row); return PD_OK;
}
pd_status_t pd_led8_pixel(pd_led8_frame_t *f,uint8_t x,uint8_t y,bool on)
{
    if(!f)return PD_EINVAL;
    if(x>=8U||y>=8U)return PD_ERANGE;
    put(f,x,y,on); return PD_OK;
}
pd_status_t pd_led8_get(const pd_led8_frame_t *f,uint8_t x,uint8_t y,bool *on)
{
    if(!f||!on)return PD_EINVAL;
    if(x>=8U||y>=8U)return PD_ERANGE;
    *on=pixel(f,x,y); return PD_OK;
}
pd_status_t pd_led8_line(pd_led8_frame_t *f,uint8_t x0,uint8_t y0,uint8_t x1,uint8_t y1,bool on)
{
    if(!f)return PD_EINVAL;
    if(x0>=8U||y0>=8U||x1>=8U||y1>=8U)return PD_ERANGE;
    int x=x0,y=y0,dx=(int)x1-x,dy=(int)y1-y;
    const int sx=dx<0?-1:1,sy=dy<0?-1:1;
    if(dx<0)dx=-dx;
    if(dy>0)dy=-dy;
    int e=dx+dy;
    for(;;){
        put(f,(unsigned)x,(unsigned)y,on);
        if(x==(int)x1&&y==(int)y1)break;
        const int k=2*e;
        if(k>=dy){e+=dy;x+=sx;}
        if(k<=dx){e+=dx;y+=sy;}
    }
    return PD_OK;
}
pd_status_t pd_led8_rect(pd_led8_frame_t *f,uint8_t x0,uint8_t y0,uint8_t x1,uint8_t y1,bool filled,bool on)
{
    if(!f)return PD_EINVAL;
    if(x0>x1||y0>y1||x1>=8U||y1>=8U)return PD_ERANGE;
    for(unsigned y=y0;y<=y1;y++)for(unsigned x=x0;x<=x1;x++)
        if(filled||x==x0||x==x1||y==y0||y==y1)put(f,x,y,on);
    return PD_OK;
}
pd_status_t pd_led8_blit(pd_led8_frame_t *dst,const pd_led8_frame_t *src,int16_t x,int16_t y,bool opaque)
{
    if(!dst||!src)return PD_EINVAL;
    const pd_led8_frame_t copy=*src;
    for(unsigned j=0;j<8U;j++)for(unsigned i=0;i<8U;i++){
        const int32_t px=(int32_t)x+(int32_t)i,py=(int32_t)y+(int32_t)j;
        const bool on=pixel(&copy,i,j);
        if(px>=0&&px<8&&py>=0&&py<8&&(opaque||on))put(dst,(unsigned)px,(unsigned)py,on);
    }
    return PD_OK;
}
pd_status_t pd_led8_shift(pd_led8_frame_t *f,int16_t dx,int16_t dy)
{
    if(!f)return PD_EINVAL;
    const pd_led8_frame_t copy=*f;
    (void)pd_led8_clear(f,false); return pd_led8_blit(f,&copy,dx,dy,false);
}
pd_status_t pd_led8_rotate(pd_led8_frame_t *f,uint8_t q)
{
    if(!f)return PD_EINVAL;
    if(q>3U)return PD_ERANGE;
    const pd_led8_frame_t old=*f;
    for(unsigned y=0;y<8U;y++)for(unsigned x=0;x<8U;x++){
        unsigned nx=x,ny=y;
        if(q==1U){nx=7U-y;ny=x;}else if(q==2U){nx=7U-x;ny=7U-y;}else if(q==3U){nx=y;ny=7U-x;}
        put(f,nx,ny,pixel(&old,x,y));
    }
    return PD_OK;
}
pd_status_t pd_led8_flip(pd_led8_frame_t *f,bool horizontal)
{
    if(!f)return PD_EINVAL;
    const pd_led8_frame_t old=*f;
    for(unsigned y=0;y<8U;y++)for(unsigned x=0;x<8U;x++)
        put(f,horizontal?7U-x:x,horizontal?y:7U-y,pixel(&old,x,y));
    return PD_OK;
}
pd_status_t pd_led8_invert(pd_led8_frame_t *f)
{
    if(!f)return PD_EINVAL;
    for(unsigned y=0;y<8U;y++)f->row[y]=(uint8_t)~f->row[y];
    return PD_OK;
}
/* Compact subset of the repository's graphics/2d/pd_gfx2d_font.c ROM,
 * ASCII 32..96; lowercase folds, remaining printable punctuation below. */
static const uint8_t font[][5]={
{0,0,0,0,0},{0,0,0x5f,0,0},{3,0,3,0,0},{0x14,0x7f,0x14,0x7f,0x14},
{0x24,0x2a,0x7f,0x2a,0x12},{0x63,0x13,8,0x64,0x63},{0x36,0x49,0x55,0x22,0x50},{0,0,3,0,0},
{0,0x1c,0x22,0x41,0},{0,0x41,0x22,0x1c,0},{0x14,8,0x3e,8,0x14},{8,8,0x3e,8,8},
{0,0x40,0x30,0,0},{8,8,8,8,8},{0,0x60,0x60,0,0},{0x20,0x10,8,4,2},
{0x3e,0x51,0x49,0x45,0x3e},{0,0x42,0x7f,0x40,0},{0x42,0x61,0x51,0x49,0x46},{0x21,0x41,0x45,0x4b,0x31},
{0x18,0x14,0x12,0x7f,0x10},{0x27,0x45,0x45,0x45,0x39},{0x3c,0x4a,0x49,0x49,0x30},{1,0x71,9,5,3},
{0x36,0x49,0x49,0x49,0x36},{6,0x49,0x49,0x29,0x1e},{0,0x36,0x36,0,0},{0,0x40,0x36,0,0},
{8,0x14,0x22,0x41,0},{0x14,0x14,0x14,0x14,0x14},{0,0x41,0x22,0x14,8},{2,1,0x51,9,6},
{0x3e,0x41,0x5d,0x55,0x1e},{0x7e,0x11,0x11,0x11,0x7e},{0x7f,0x49,0x49,0x49,0x36},{0x3e,0x41,0x41,0x41,0x22},
{0x7f,0x41,0x41,0x22,0x1c},{0x7f,0x49,0x49,0x49,0x41},{0x7f,9,9,9,1},{0x3e,0x41,0x49,0x49,0x7a},
{0x7f,8,8,8,0x7f},{0,0x41,0x7f,0x41,0},{0x20,0x40,0x41,0x3f,1},{0x7f,8,0x14,0x22,0x41},
{0x7f,0x40,0x40,0x40,0x40},{0x7f,2,0x0c,2,0x7f},{0x7f,4,8,0x10,0x7f},{0x3e,0x41,0x41,0x41,0x3e},
{0x7f,9,9,9,6},{0x3e,0x41,0x51,0x21,0x5e},{0x7f,9,0x19,0x29,0x46},{0x46,0x49,0x49,0x49,0x31},
{1,1,0x7f,1,1},{0x3f,0x40,0x40,0x40,0x3f},{0x1f,0x20,0x40,0x20,0x1f},{0x7f,0x20,0x18,0x20,0x7f},
{0x63,0x14,8,0x14,0x63},{3,4,0x78,4,3},{0x61,0x51,0x49,0x45,0x43},{0,0x7f,0x41,0x41,0},
{2,4,8,0x10,0x20},{0,0x41,0x41,0x7f,0},{4,2,1,2,4},{0x40,0x40,0x40,0x40,0x40},{0,1,2,0,0},
{8,0x36,0x41,0,0},{0,0,0x7f,0,0},{0,0,0x41,0x36,8},{8,4,8,0x10,8}
};
static const uint8_t *glyph(char c)
{
    unsigned a=(unsigned char)c;
    if(a>=97U&&a<=122U)a-=32U;
    if(a>=123U&&a<=126U)return font[65U+a-123U];
    if(a<32U||a>96U)a=63U;
    return font[a-32U];
}
pd_status_t pd_led8_char(pd_led8_frame_t *f,char ch,int16_t x,int16_t y,bool opaque)
{
    if(!f)return PD_EINVAL;
    const uint8_t *g=glyph(ch);
    for(unsigned j=0;j<7U;j++)for(unsigned i=0;i<5U;i++){
        const int32_t px=(int32_t)x+(int32_t)i,py=(int32_t)y+(int32_t)j;
        const bool on=(g[i]&bit(j))!=0U;
        if(px>=0&&px<8&&py>=0&&py<8&&(opaque||on))put(f,(unsigned)px,(unsigned)py,on);
    }
    return PD_OK;
}
pd_status_t pd_led8_scroll_start(pd_led8_scroll_t *s,const char *text,size_t len,uint16_t step,bool right,bool loop,uint32_t now)
{
    if(!s||!text)return PD_EINVAL;
    if(len==0U||len>PD_LED8_TEXT_MAX||step==0U)return PD_ERANGE;
    pd_led8_scroll_t v={0};
    (void)memcpy(v.text,text,len); v.length=(uint16_t)len; v.step_ms=step;
    v.right=right; v.loop=loop; v.ready=true; v.dirty=true; v.last_ms=now;
    *s=v; return PD_OK;
}
pd_status_t pd_led8_scroll_tick(pd_led8_scroll_t *s,uint32_t now,pd_led8_frame_t *f)
{
    if(!s||!f)return PD_EINVAL;
    if(!s->ready)return PD_ENOTREADY;
    const uint32_t width=(uint32_t)s->length*6U, period=width+8U;
    const uint32_t steps=(now-s->last_ms)/s->step_ms;
    if(!s->done&&steps!=0U){
        s->last_ms+=steps*s->step_ms;
        if(s->loop)s->offset=(uint16_t)(((uint32_t)s->offset+steps%period)%period);
        else if(steps>=period-s->offset){s->offset=(uint16_t)period;s->done=true;}
        else s->offset=(uint16_t)((uint32_t)s->offset+steps);
        s->dirty=true;
    }
    if(!s->dirty)return PD_EBUSY;
    (void)pd_led8_clear(f,false);
    const int32_t origin=s->right?(int32_t)s->offset-(int32_t)width:8-(int32_t)s->offset;
    for(unsigned x=0;x<8U;x++){
        const int32_t pos=(int32_t)x-origin;
        if(pos>=0&&(uint32_t)pos<width){
            const unsigned k=(unsigned)pos%6U;
            if(k<5U){const uint8_t g=glyph(s->text[(unsigned)pos/6U])[k];
                for(unsigned y=0;y<7U;y++)if((g&bit(y))!=0U)put(f,x,y,true);}
        }
    }
    s->dirty=false; return PD_OK;
}
