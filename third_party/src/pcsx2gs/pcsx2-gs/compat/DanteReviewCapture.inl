// Private QA only. R13 records each actual presented field with its GS and guest
// counters. R12's older tools expect its decimated guest-only file format.
void CaptureDanteReview(){
    static const char* full=std::getenv("DOD_R13_REVIEW_RAW");
    static const char* legacy=std::getenv("DOD_R12_REVIEW_RAW");
    const bool all=full && *full;
    if(!all && (!legacy || !*legacy))return;
    const uint32_t tick=uint32_t(dante_blade::state.load(std::memory_order_acquire)>>32);
    static uint32_t last=0;
    if(all){
        if(tick<2000 || tick>20000)return;
    }else if(tick<2150 || tick>6900 || (tick&1u) || tick==last)return;
    last=tick;
    static std::FILE* file=std::fopen(all?full:legacy,"wbx");
    if(!file)return;
    u32 w=0,h=0;
    static std::vector<u32> pixels;
    if(!GSSaveSnapshotToMemory(480,360,true,false,&w,&h,&pixels) || w!=480 || h!=360 || pixels.size()!=w*h)return;
    const uint64_t field=g_dodGsField;
    if((all && std::fwrite(&field,sizeof(field),1,file)!=1) || std::fwrite(&tick,4,1,file)!=1 || std::fwrite(pixels.data(),4,pixels.size(),file)!=pixels.size()){
        std::fclose(file);file=nullptr;
    }
}
