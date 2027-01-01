#include "ui/SavedViews.h"
#include <cassert>
#include <format>
#include <iostream>
using namespace xv;
int main() {
    std::vector<CameraConfig> cameras(4);
    cameras[0].did="dual";
    cameras[1].did="dual"; cameras[1].channel="10";
    cameras[2].did="single"; cameras[3].did="new";
    cameras[0].ip="private";
    auto j=saved::snapshot(cameras,GridLayout::TwoByTwo,1,true);
    assert(j.dump().find("private")==std::string::npos);
    auto path=std::filesystem::temp_directory_path()/std::format(L"view-test-{}.json",GetCurrentProcessId());
    assert(saved::write(path,j));
    assert(saved::read(path)==j);
    assert(saved::write(path,j));
    std::filesystem::remove(path);
    assert(saved::resolve(saved::read(path),cameras).order.empty());
    std::vector<int> ids{0,1,2,3};
    int count=0;
    do {
        std::vector<CameraConfig> current;
        for(auto id:ids) current.push_back(cameras[id]);
        auto p=saved::resolve(j,current);
        assert(p.order.size()==4 && p.focus && p.selected==1 && p.layout==GridLayout::TwoByTwo);
        for(int i=0;i<4;i++) assert(ids[p.order[i]]==i);
        ++count;
    } while(std::next_permutation(ids.begin(),ids.end()));
    cameras[0].channel="0";
    cameras[1].did="added";
    auto p=saved::resolve(j,cameras);
    assert((p.order==std::vector<size_t>{0,2,3,1}) && !p.focus && p.selected==-1);
    assert(saved::resolve(j,{cameras[1]}).order.empty());
    j["layout"]=99;
    assert(saved::resolve(j,cameras).order.empty());
    assert(saved::resolve(saved::Json::parse("{",nullptr,false),cameras).order.empty());
    std::cout<<count<<" permutations, missing and new lenses, invalid data, persistence OK\n";
}
