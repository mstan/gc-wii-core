// SPDX-License-Identifier: MIT
// Included inside Aurora's selected retail command processor namespace.
// Retain the original XF projection/viewport, then own raster mapping once
// when their inputs or wrapped scissor change. Host viewport stays in bounds.
static float machine_viewport[6]{};
static decltype(g_gxState.proj) machine_projection;
static decltype(g_gxState.logicalViewport) machine_raster_viewport;
static decltype(g_gxState.logicalScissor) machine_raster_scissor;
static bool machine_viewport_valid{},machine_projection_valid{},machine_raster_dirty=true;
static float machine_view_scale=1.f,machine_view_anchor_x=0.f,machine_view_anchor_y=0.f;
static float machine_ui_scale_x=1.f,machine_ui_scale_y=1.f,machine_ui_anchor_x=0.f,machine_ui_anchor_y=0.f;

// UI framing is in full EFB coordinates, independent of the legacy local
// viewport framing used by split-screen. Its clipping follows its geometry.
extern "C" void gcnllr_aurora_retail_ui_transform(float sx,float sy,float ax,float ay) {
    if(machine_ui_scale_x==sx && machine_ui_scale_y==sy &&
       machine_ui_anchor_x==ax && machine_ui_anchor_y==ay)return;
    machine_ui_scale_x=sx;machine_ui_scale_y=sy;
    machine_ui_anchor_x=ax;machine_ui_anchor_y=ay;machine_raster_dirty=true;
}

extern "C" void gcnllr_aurora_retail_view_framing(float scale,float anchor_x,float anchor_y) {
    machine_view_scale=scale;
    machine_view_anchor_x=anchor_x;
    machine_view_anchor_y=anchor_y;
    machine_raster_dirty=true;
}

static void machine_raster() {
    if(!machine_viewport_valid || !machine_projection_valid)return;
    if(!machine_raster_dirty) {
        // Typed host draws share the command encoder but own their raster.
        // The original machine inputs did not change, so restore the already
        // derived raster rather than leaving a native GUI/J3D viewport active.
        if(g_gxState.logicalViewport!=machine_raster_viewport)set_logical_viewport(machine_raster_viewport);
        if(g_gxState.logicalScissor!=machine_raster_scissor)set_logical_scissor(machine_raster_scissor);
        return;
    }
    machine_raster_dirty=false;
    const auto& bp=g_gxState.bpRegCache;
    const auto origin=gcnllr::raster_origin(machine_viewport,bp[0x20],bp[0x21],bp[0x59]);
    float projection[4][4],viewport[6];
    static_assert(sizeof(projection)==sizeof(machine_projection));
    std::memcpy(projection,&machine_projection,sizeof(projection));
    if(machine_view_scale!=1.f) {
        const float offset=1.f-machine_view_scale;
        for(unsigned i=0;i<4;++i) {
            projection[0][i]=machine_view_scale*projection[0][i]+offset*machine_view_anchor_x*projection[3][i];
            projection[1][i]=machine_view_scale*projection[1][i]+offset*machine_view_anchor_y*projection[3][i];
        }
    }
    std::memcpy(viewport,machine_viewport,sizeof(viewport));
    gcnllr::remap_raster_viewport(projection,viewport,origin,640,480);
    for(unsigned i=0;i<4;++i) {
        if(machine_ui_scale_x!=1.f)
            projection[0][i]=machine_ui_scale_x*projection[0][i]+(1.f-machine_ui_scale_x)*machine_ui_anchor_x*projection[3][i];
        if(machine_ui_scale_y!=1.f)
            projection[1][i]=machine_ui_scale_y*projection[1][i]+(1.f-machine_ui_scale_y)*machine_ui_anchor_y*projection[3][i];
    }
    std::memcpy(&g_gxState.proj,projection,sizeof(projection));
    const int left=std::clamp(int((bp[0x20]>>12)&2047)-origin.x,0,640);
    const int top=std::clamp(int(bp[0x20]&2047)-origin.y,0,480);
    const int right=std::clamp(int((bp[0x21]>>12)&2047)+1-origin.x,left,640);
    const int bottom=std::clamp(int(bp[0x21]&2047)+1-origin.y,top,480);
    int ui_left=left,ui_right=right,ui_top=top,ui_bottom=bottom;
    auto clip=[](int a,int b,int size,float scale,float anchor,int& out_a,int& out_b) {
        if(scale==1.f)return;
        const float shift=(1.f-scale)*(anchor+1.f)*float(size)*.5f;
        out_a=std::clamp(int(std::floor(scale*a+shift)),0,size);
        out_b=b==a ? out_a : std::clamp(int(std::ceil(scale*b+shift)),out_a,size);
    };
    clip(left,right,640,machine_ui_scale_x,machine_ui_anchor_x,ui_left,ui_right);
    clip(top,bottom,480,machine_ui_scale_y,machine_ui_anchor_y,ui_top,ui_bottom);
    set_logical_scissor({ui_left,ui_top,ui_right-ui_left,ui_bottom-ui_top});
    set_logical_viewport({0,0,640,480,
        gcnllr::normalized_viewport_depth(machine_viewport[5]-machine_viewport[2]),
        gcnllr::normalized_viewport_depth(machine_viewport[5])});
    machine_raster_viewport=g_gxState.logicalViewport;
    machine_raster_scissor=g_gxState.logicalScissor;
    g_gxState.stateDirty=true;
}
