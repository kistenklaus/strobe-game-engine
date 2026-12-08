#pragma once

#include "cmd_model.hpp"
#include "op_model.hpp"
#include "strobe/flowlog/meta/relation.hpp"
#include <strobe/flowlog/meta/model.hpp>

struct Buffer : strobe::flowlog::meta::Entity {
  explicit Buffer(std::string_view name) noexcept : name(name) {}
  std::string name;
};

struct Image : strobe::flowlog::meta::Entity {
  explicit Image(std::string_view name) noexcept : name(name) {}
  std::string name;
};

struct Access : strobe::flowlog::meta::Entity {
  explicit Access(std::string_view name) noexcept : name(name) {}
  std::string name;
};

struct ImageLayout : strobe::flowlog::meta::Entity {
  explicit ImageLayout(std::string_view name) noexcept : name(name) {}
  std::string name;
};

class CmdBarrierModel {
public:
  explicit CmdBarrierModel(strobe::flowlog::meta::Model *model, OpModel &op,
                           CmdModel &cmd)
      : access_none(model->let<Access>("access-none")),
        access_attachment(model->let<Access>("access-attachment")),
        access_vertex_attribute(model->let<Access>("access-vertex-attribute")),
        access_index(model->let<Access>("access-index")),
        access_shader(model->let<Access>("access-shader")),

        image_layout_undefined(
            model->let<ImageLayout>("image-layout-undefined")),
        image_layout_attachment(
            model->let<ImageLayout>("image-layout-attachment")),
        image_layout_present(model->let<ImageLayout>("image-layout-present")),

        pipeline_barrier(model->def<Operation>()),
        buffer_read_access(model->def<Operation, Buffer, Access>()),
        buffer_write_access(model->def<Operation, Buffer, Access>()),
        image_read_access(model->def<Operation, Image, Access, ImageLayout>()),
        image_write_access(model->def<Operation, Image, Access, ImageLayout>()),
        image_discard(model->def<Operation, Image>()),

        barrier_scope(model->def<Operation, Operation>()),
        buffer_barrier(model->def<Operation, Buffer, Access, Access>()),
        image_barrier(model->def<Operation, Image, Access, ImageLayout, Access,
                                 ImageLayout>()) {
    using strobe::flowlog::meta::Any;

    // all operations happening after the barrier
    auto barrier_release_scope = model->def<Operation, Operation>();
    model->given([&](Any<Operation> a, Any<Operation> b) {
      barrier_release_scope(a, b) |=
          pipeline_barrier(a) && cmd.happens_before(a, b);
    });

    auto has_successor_barrier = model->def<Operation>();
    model->given([&](Any<Operation> a, Any<Operation> b) {
      has_successor_barrier(a) |=
          cmd.happens_before(a, b) && pipeline_barrier(b);
    });

    model->given([&](Any<Operation> a, Any<Operation> b, Any<Operation> c) {
      barrier_scope(a, b) |= pipeline_barrier(a) && pipeline_barrier(c) &&
                             cmd.happens_before(a, c) &&
                             barrier_release_scope(a, b) &&
                             !barrier_release_scope(c, b);

      barrier_scope(a, b) |= pipeline_barrier(a) && !has_successor_barrier(a) &&
                             cmd.happens_before(a, b);
    });

    model->given([&](Any<Operation> a, Any<Operation> b, Any<Operation> c,
                     Any<Buffer> buffer, Any<Access> src, Any<Access> dst) {
      buffer_barrier(b, buffer, src, dst) |=
          barrier_scope(b, c) &&                 //
          buffer_write_access(a, buffer, src) && //
          buffer_read_access(c, buffer, dst) &&  //
          cmd.happens_before(a, b) && cmd.happens_before(b, c);
    });

    model->given([&](Any<Operation> a, Any<Operation> b, Any<Operation> c,
          Any<Image> image, Any<Access> srcAccess, Any<Access> dstAccess, 
          Any<ImageLayout> srcLayout, Any<ImageLayout> dstLayout) {
        image_barrier(b, image, srcAccess, srcLayout, dstAccess, dstLayout) |= 
          barrier_scope(b,c) && 
          image_write_access(a, image, srcAccess, srcLayout) && 
          image_write_access(c, image, dstAccess, dstLayout) && 
          cmd.happens_before(a,b) && cmd.happens_before(b,c);
    });
  }

  Access *access_none;
  Access *access_attachment;
  Access *access_vertex_attribute;
  Access *access_index;
  Access *access_shader;

  ImageLayout *image_layout_undefined;
  ImageLayout *image_layout_attachment;
  ImageLayout *image_layout_present;

  strobe::flowlog::meta::Relation<Operation> pipeline_barrier;
  strobe::flowlog::meta::Relation<Operation, Buffer, Access> buffer_read_access;
  strobe::flowlog::meta::Relation<Operation, Buffer, Access> buffer_write_access;

  strobe::flowlog::meta::Relation<Operation, Image, Access, ImageLayout>
      image_read_access;
  strobe::flowlog::meta::Relation<Operation, Image, Access, ImageLayout>
      image_write_access;

  strobe::flowlog::meta::Relation<Operation, Image> image_discard;

  strobe::flowlog::meta::Relation<Operation, Operation> barrier_scope;

  strobe::flowlog::meta::Relation<Operation, Buffer, Access, Access> buffer_barrier;

  strobe::flowlog::meta::Relation<Operation, Image, Access, ImageLayout, Access,
                            ImageLayout>
      image_barrier;
};
