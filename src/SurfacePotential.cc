// Copyright (c) 2009-2024 The Regents of the University of Michigan.
// Part of HOOMD-blue, released under the BSD 3-Clause License.

#include "SurfacePotential.h"

namespace hoomd
    {
namespace hpmc
    {

SurfacePotential::SurfacePotential(std::shared_ptr<SystemDefinition> sysdef)
    : ExternalPotential(sysdef), m_params(sysdef->getParticleData()->getNTypes())
    {
    }

LongReal SurfacePotential::particleEnergyImplementation(uint64_t timestep,
                                                        unsigned int tag_i,
                                                        unsigned int type_i,
                                                        const vec3<LongReal>& r_i,
                                                        const quat<LongReal>& q_i,
                                                        LongReal charge_i,
                                                        Trial trial)
    {
    // see if _particle_ is within interaction range
    // r_sq = distance from particle center to wall
    // return 0.0;
    const auto& param = m_params[type_i];
    auto r_sq_i = fabs(dot(m_plane_normal, r_i - m_plane_origin));
    if (r_sq_i > param.m_max_extent_sq)
        {
        return 0.0;
        }

    auto num_facets = static_cast<unsigned int>(param.m_position.size());
    LongReal energy = 0.0;
    LongReal max_cos_theta = -2.0;
    LongReal exp_val;
    for (unsigned int i = 0; i < num_facets; i++)
        {
        auto facet_pos = rotate(q_i, param.m_position[i]) + r_i;
        auto facet_to_surface_distance
            = dot(m_plane_normal, facet_pos) - dot(m_plane_origin, m_plane_normal);
        if (facet_to_surface_distance > param.m_rcut)
            {
            continue;
            }
        auto facet_normal = rotate(q_i, param.m_normal[i]);
        LongReal surface_dot_plane = dot(-facet_normal, m_plane_normal);
        if (param.m_include_orientational_factor
            && surface_dot_plane <= param.m_cos_maximum_misalignment)
            {
            continue;
            }

        if (surface_dot_plane > max_cos_theta)
            {
            max_cos_theta = surface_dot_plane;
            exp_val = fast::exp(-0.5 * (facet_to_surface_distance - param.m_r_eq)
                                * (facet_to_surface_distance - param.m_r_eq) / param.m_sigma_2);
            LongReal epsilon = param.m_epsilon * param.m_face_areas[i] / param.m_max_face_area;
            energy = epsilon * (exp_val - param.m_gauss_exp_r_cut);
            if (param.m_include_orientational_factor)
                {
                energy
                    *= surface_dot_plane
                       * (1.0
                          + (surface_dot_plane - 1.0) / (1.0 - param.m_cos_maximum_misalignment));
                }
            if (param.m_epsilon_normal != 0.0)
                {
                LongReal angle_surface_normal_facet_normal = fast::acos(surface_dot_plane);
                LongReal sin_surface_facet_n
                    = fast::pow(fast::sin(angle_surface_normal_facet_normal),
                                param.m_theta_elevation_exponent);
                energy -= param.m_epsilon_normal * sin_surface_facet_n;
                }
            }
        }
    return energy;
    }

void SurfacePotential::setParamsPython(const std::string& particle_type, pybind11::dict params)
    {
    unsigned int particle_type_id = m_sysdef->getParticleData()->getTypeByName(particle_type);
    m_params[particle_type_id] = ParamType(params);
    }

pybind11::dict SurfacePotential::getParamsPython(const std::string& particle_type)
    {
    unsigned int particle_type_id = m_sysdef->getParticleData()->getTypeByName(particle_type);
    return m_params[particle_type_id].asDict();
    }

SurfacePotential::ParamType::ParamType(pybind11::dict params)
    {
    pybind11::dict v = params;
    if (v.is_none())
        {
        m_position.clear();
        m_normal.clear();
        m_face_areas.clear();

        return;
        }

    m_include_orientational_factor = v["include_orientational_factor"].cast<bool>();
    m_epsilon = v["epsilon"].cast<LongReal>();
    m_epsilon_normal = v["epsilon_normal"].cast<LongReal>();
    m_theta_elevation_exponent = v["theta_elevation_exponent"].cast<LongReal>();
    m_cos_theta_elevation_cutoff = v["cos_theta_elevation_cutoff"].cast<LongReal>();
    m_maximum_misalignment = v["misalignment_cutoff"].cast<LongReal>();
    m_cos_maximum_misalignment = cos(m_maximum_misalignment);
    m_r_eq = v["r_eq"].cast<LongReal>();
    m_rcut = v["r_cut"].cast<LongReal>();
    m_sigma_2 = v["sigma"].cast<LongReal>() * v["sigma"].cast<LongReal>();
    m_gauss_exp_r_cut = fast::exp(-0.5 * (m_rcut - m_r_eq) * (m_rcut - m_r_eq) / m_sigma_2);

    // unpack vector quantities
    pybind11::list positions = v["positions"];
    pybind11::list normals = v["normals"];
    pybind11::list areas = v["face_areas"];

    auto N = pybind11::len(positions);
    m_normal.resize(N);
    m_face_areas.resize(N);
    m_position.resize(N);
    LongReal max_extent_sq = 0.0;
    for (unsigned int i = 0; i < N; i++)
        {
        pybind11::tuple pos_python = positions[i];
        pybind11::tuple normal_python = normals[i];

        m_position[i] = vec3<LongReal>(pos_python[0].cast<LongReal>(),
                                       pos_python[1].cast<LongReal>(),
                                       pos_python[2].cast<LongReal>());
        max_extent_sq = std::fmax(dot(m_position[i], m_position[i]), max_extent_sq);
        m_normal[i] = vec3<LongReal>(normal_python[0].cast<LongReal>(),
                                     normal_python[1].cast<LongReal>(),
                                     normal_python[2].cast<LongReal>());
        m_face_areas[i] = areas[i].cast<LongReal>();
        m_max_face_area = std::max(m_max_face_area, m_face_areas[i]);
        }
    m_max_extent_sq = (sqrt(max_extent_sq) + m_rcut) * (sqrt(max_extent_sq) + m_rcut);
    }

pybind11::dict SurfacePotential::ParamType::asDict()
    {
    size_t N = m_position.size();
    if (N == 0)
        {
        return pybind11::none();
        }
    pybind11::list positions;
    pybind11::list normals;
    pybind11::list areas;
    for (unsigned int i = 0; i < N; i++)
        {
        positions.append(pybind11::make_tuple(m_position[i].x, m_position[i].y, m_position[i].z));
        normals.append(pybind11::make_tuple(m_normal[i].x, m_normal[i].y, m_normal[i].z));
        areas.append(m_face_areas[i]);
        }

    pybind11::dict pydict;
    pydict["epsilon"] = m_epsilon;
    pydict["theta_elevation_exponent"] = m_theta_elevation_exponent;
    pydict["epsilon_normal"] = m_epsilon_normal;
    pydict["cos_theta_elevation_cutoff"] = m_cos_theta_elevation_cutoff;
    pydict["include_orientational_factor"] = m_include_orientational_factor;
    pydict["misalignment_cutoff"] = m_maximum_misalignment;
    pydict["r_eq"] = m_r_eq;
    pydict["r_cut"] = m_rcut;
    pydict["sigma"] = sqrt(m_sigma_2);
    pydict["positions"] = positions;
    pydict["normals"] = normals;
    pydict["face_areas"] = areas;
    return pydict;
    }

namespace detail
    {
void export_SurfacePotential(pybind11::module& m)
    {
    pybind11::class_<SurfacePotential, ExternalPotential, std::shared_ptr<SurfacePotential>>(
        m,
        "SurfacePotential")
        .def(pybind11::init<std::shared_ptr<SystemDefinition>>())
        .def("setParams", &SurfacePotential::setParamsPython)
        .def("getParams", &SurfacePotential::getParamsPython)
        .def_property("plane_origin",
                      &SurfacePotential::getPlaneOrigin,
                      &SurfacePotential::setPlaneOrigin)
        .def_property("plane_normal",
                      &SurfacePotential::getPlaneNormal,
                      &SurfacePotential::setPlaneNormal);
    }
    } // end namespace detail
    } // end namespace hpmc
    } // end namespace hoomd
