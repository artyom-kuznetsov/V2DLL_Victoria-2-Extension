#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>
namespace crisis_model {
struct Culture { unsigned id; unsigned union_id; std::int64_t population; bool recognized; bool active; };
struct Candidate { unsigned country; bool landed; std::vector<Culture> cultures; unsigned tag = 0; };
struct Input { std::vector<unsigned> owner_unions; std::vector<unsigned> landed_unions; std::vector<Candidate> countries; };
inline bool contains(const std::vector<unsigned>& x, unsigned value) { return std::find(x.begin(),x.end(),value)!=x.end(); }
inline void filter(Input& v) {
 for (auto& c:v.countries) for (auto& x:c.cultures) x.active=!x.recognized;
 for (size_t i=0;i<v.countries.size();++i) {
  auto& c=v.countries[i]; std::vector<unsigned> groups;
  for (const auto& x:c.cultures) if(x.active && x.union_id && !contains(groups,x.union_id)) groups.push_back(x.union_id);
  for(unsigned g:groups) if(contains(v.landed_unions,g))
   for(size_t j=0;j<v.countries.size();++j) if(i!=j && !v.countries[j].landed)
    for(auto& x:v.countries[j].cultures) if(x.active && x.union_id==g) x.active=false;
  for(auto& x:c.cultures) if(x.active && x.union_id && contains(v.owner_unions,x.union_id)) x.active=false;
 }
}
inline std::int64_t score(const Candidate& c) {
 std::int64_t n=0; std::vector<unsigned> seen;
 for(const auto& x:c.cultures) if(x.active && !contains(seen,x.id)){seen.push_back(x.id);n+=x.population;}
 return n;
}
inline std::int64_t ratio(std::int64_t numerator,std::int64_t total) {
 return total>0 ? (numerator*1000)/total : 0;
}
}