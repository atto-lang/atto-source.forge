import { startup } from './frontend.mjs';

// Specialize closed spawn sites to immutable callback addresses, never
// caller storage. ScalarActor runs these under its native turn and mailbox.
export function emit(p) {
  if (p.isolated) throw Error('E_UNSUPPORTED: isoactor scheduling');
  const lines = [
    '#include "runtime/scalar_actor.hpp"',
    '#include <iostream>',
    '#include <stdexcept>',
    '#include <memory>',
    'using Actor=oresforge::runtime::ScalarActor;',
    'using I=int64_t;',
    'static I checked(I x,I y,bool sub){I r;if(sub?__builtin_sub_overflow(x,y,&r):__builtin_add_overflow(x,y,&r))throw std::overflow_error("E_OVERFLOW");return r;}',
    'static I receive(OresActorI64Heap* h,uint64_t d,uint64_t e,I mail){',
    ' I value=ores_actor_i64_heap_field_read(h,d,e,0);',
    p.counter
      ? ' if(mail==0)throw std::domain_error("E_DIV_ZERO");value=checked(value,mail,false);ores_actor_i64_heap_field_write(h,d,e,0,value);'
      : ' (void)mail;',
    ' return value;',
    '}',
    'static I deliver(Actor& child,I mail){',
    ' if(child.try_send(child.ref(),mail)!=Actor::Send::Accepted)throw std::logic_error("send");',
    ' auto result=child.run_one();if(result.status!=Actor::Turn::Executed)throw std::logic_error("receive");return result.value;',
    '}',
    'static auto spawn(uint64_t id,Actor::Initializer init){',
    ' auto a=std::make_unique<Actor>(id,1,1,init,receive);',
    ' if(a->run_one().status!=Actor::Turn::Initialized)throw std::logic_error("startup");return a;',
    '}',
    'int main() try {',
  ];
  for (const [i, { args }] of p.instances.entries()) {
    const values = [];
    for (const a of args) {
      values[a.slot] = a.value === '-9223372036854775808' ? 'INT64_MIN' : a.value + 'LL';
      if (a.trace) lines.push(' std::cout<<' + values[a.slot] + ';');
    }
    lines.push(' auto init' + i + '=[](OresActorI64Heap* h,uint64_t d,uint64_t e){');
    if (p.guard)
      lines.push(
        ' if(' +
          values[p.guard.slot] +
          '==' +
          p.guard.excluded +
          'LL)throw std::runtime_error("E_INIT_FAILURE");',
      );
    const expr = startup(
      p,
      (k) => values[k],
      (op, a, b) => 'checked(' + a + ',' + b + ',' + (op === '-') + ')',
    );
    lines.push(
      '  ores_actor_i64_heap_field_init_mutable(h,d,e,0,' + expr + ');',
      ' };',
      ' auto a' + i + '=spawn(' + (i + 1) + ',init' + i + ');',
    );
  }
  if (p.counter)
    lines.push(
      ' uint64_t generation=1;I mail;while(std::cin>>mail){',
      '  try{std::cout<<deliver(*a0,mail)<<"\\n";}',
      '  catch(const std::domain_error&){if(generation>=17)throw std::runtime_error("E_RESTART_LIMIT");a0.reset();a0=spawn(++generation,init0);}',
      ' }',
    );
  else {
    for (const i of p.instances.keys())
      lines.push(' const I reply' + i + '=deliver(*a' + i + ',0);a' + i + '->stop();');
    for (const w of p.writes)
      lines.push(' std::cout<<' + (typeof w === 'string' ? JSON.stringify(w) : 'reply' + w) + ';');
  }
  lines.push('} catch(const std::exception& e){std::cerr<<e.what();return 1;}');
  return lines.join('\n');
}
